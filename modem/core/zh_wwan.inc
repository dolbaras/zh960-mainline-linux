/*
 * ttyC0 (AT-порт модема) как порт подсистемы WWAN: /dev/wwan0at0, с ним работает ModemManager.
 * Включается в ccci_tty.c, потому что пользуется его статическими структурами. Пока порт открыт,
 * /dev/ttyC0 занят (и наоборот): у канала один читатель.
 */
#include <linux/platform_device.h>
#include <linux/skbuff.h>
#include <linux/wwan.h>

static struct platform_device *zh_wwan_pdev;
static struct wwan_port *zh_wwan_port;
static bool zh_wwan_open;
static int zh_at_log;
module_param_named(at_log, zh_at_log, int, 0644);
MODULE_PARM_DESC(at_log, "писать AT-команды в dmesg (отладка)");

static void zh_wwan_rx(struct work_struct *work)
{
	tty_instance_t *t = &tty_ctlb[0]->ccci_tty_modem;
	ccci_msg_t msg;
	int size;

	while (READ_ONCE(zh_wwan_open) && (size = ccci_tty_readable(t)) > 0) {
		unsigned int read = t->shared_mem->rx_control.read;
		unsigned int length = t->shared_mem->rx_control.length;
		const char *ring = t->shared_mem->buffer;
		int part = min_t(int, size, length - read);
		struct sk_buff *skb = alloc_skb(size, GFP_KERNEL);

		if (!skb)
			return;
		rmb();
		skb_put_data(skb, ring + read, part);
		if (size > part)
			skb_put_data(skb, ring, size - part);
		t->shared_mem->rx_control.read = (read + size) % length;
		mb();

		msg.magic = 0xFFFFFFFF;
		msg.id = t->channel;
		msg.channel = t->uart_rx_ack;
		msg.reserved = 0;
		ccci_message_send(t->m_md_id, &msg, 1);
		wwan_port_rx(zh_wwan_port, skb);
	}
}
static DECLARE_WORK(zh_wwan_rx_work, zh_wwan_rx);

static void zh_wwan_kick(void)	/* из тасклета приёма */
{
	if (READ_ONCE(zh_wwan_open))
		schedule_work(&zh_wwan_rx_work);
}

static int zh_wwan_start(struct wwan_port *port)
{
	tty_instance_t *t = &tty_ctlb[0]->ccci_tty_modem;

	mutex_lock(&t->ccci_tty_mutex);
	if (t->count) {
		mutex_unlock(&t->ccci_tty_mutex);
		return -EBUSY;
	}
	t->count++;
	t->ready = 1;
	mutex_unlock(&t->ccci_tty_mutex);
	WRITE_ONCE(zh_wwan_open, true);
	schedule_work(&zh_wwan_rx_work);
	return 0;
}

static void zh_wwan_stop(struct wwan_port *port)
{
	tty_instance_t *t = &tty_ctlb[0]->ccci_tty_modem;

	WRITE_ONCE(zh_wwan_open, false);
	cancel_work_sync(&zh_wwan_rx_work);
	mutex_lock(&t->ccci_tty_mutex);
	t->count--;
	mutex_unlock(&t->ccci_tty_mutex);
}

/*
 * Прошивка 2G падает («Fatal error 2819») на запросе персональных блокировок AT+CLCK="P?" без SIM,
 * а ModemManager спрашивает их при каждом опросе. Отвечаем за модем ERROR (блокировка не
 * поддерживается) и команду не передаём.
 */
static bool zh_wwan_refuse(struct sk_buff *skb)
{
	static const char cmd[] = "AT+CLCK=\"P", err[] = "\r\nERROR\r\n";
	char head[sizeof(cmd) - 1];
	struct sk_buff *reply;

	if (skb->len < sizeof(head) || skb_copy_bits(skb, 0, head, sizeof(head)) ||
	    strncasecmp(head, cmd, sizeof(head)))
		return false;
	reply = alloc_skb(sizeof(err) - 1, GFP_KERNEL);
	if (reply) {
		skb_put_data(reply, err, sizeof(err) - 1);
		wwan_port_rx(zh_wwan_port, reply);
	}
	return true;
}

static int zh_wwan_tx(struct wwan_port *port, struct sk_buff *skb)
{
	tty_instance_t *t = &tty_ctlb[0]->ccci_tty_modem;
	unsigned int done = 0, tries = 0;
	ccci_msg_t msg;
	int ret = 0;

	if (zh_at_log) {
		char dbg[64];
		unsigned int n = min_t(unsigned int, skb->len, sizeof(dbg) - 1);

		skb_copy_bits(skb, 0, dbg, n);
		dbg[n] = 0;
		pr_info("zh960_ccci: AT> %*pE\n", n, dbg);
	}
	if (zh_wwan_refuse(skb)) {
		consume_skb(skb);
		return 0;
	}
	mutex_lock(&t->ccci_tty_mutex);
	while (done < skb->len) {
		unsigned int write = t->shared_mem->tx_control.write;
		unsigned int length = t->shared_mem->tx_control.length;
		char *ring = t->shared_mem->buffer + length;
		int n = min_t(int, ccci_tty_writeable(t), skb->len - done);
		int part;

		if (n <= 0) {
			if (++tries > 200) {
				ret = -EAGAIN;
				break;
			}
			msleep(10);
			continue;
		}
		part = min_t(int, n, length - write);
		skb_copy_bits(skb, done, ring + write, part);
		if (n > part)
			skb_copy_bits(skb, done + part, ring, n - part);
		wmb();
		t->shared_mem->tx_control.write = (write + n) % length;
		mb();

		msg.addr = 0;
		msg.len = n;
		msg.channel = t->uart_tx;
		msg.reserved = 0;
		if (ccci_message_send(t->m_md_id, &msg, 1) != sizeof(msg)) {
			ret = -EIO;
			break;
		}
		done += n;
	}
	mutex_unlock(&t->ccci_tty_mutex);
	if (!ret)
		consume_skb(skb);
	return ret;
}

static const struct wwan_port_ops zh_wwan_ops = {
	.start = zh_wwan_start,
	.stop = zh_wwan_stop,
	.tx = zh_wwan_tx,
};

/*
 * Порт создаёт и убирает служба zh960-modem: 1 после BOOT_READY, 0 при аварии. Раньше нельзя:
 * ModemManager опросил бы немой порт и отбросил устройство.
 */
static int zh_wwan_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int ret = kstrtobool(val, &on);

	if (ret || !tty_ctlb[0])
		return ret ?: -ENODEV;
	if (!on) {
		if (zh_wwan_port)
			wwan_remove_port(zh_wwan_port);
		zh_wwan_port = NULL;
		return 0;
	}
	if (zh_wwan_port)
		return 0;
	if (!zh_wwan_pdev) {
		struct platform_device *pdev = platform_device_register_simple("zh960-modem", -1, NULL, 0);

		if (IS_ERR(pdev))
			return PTR_ERR(pdev);
		zh_wwan_pdev = pdev;
	}
	zh_wwan_port = wwan_create_port(&zh_wwan_pdev->dev, WWAN_PORT_AT, &zh_wwan_ops, NULL, NULL);
	if (IS_ERR(zh_wwan_port)) {
		ret = PTR_ERR(zh_wwan_port);
		zh_wwan_port = NULL;
	}
	return ret;
}

static const struct kernel_param_ops zh_wwan_param = { .set = zh_wwan_set };
module_param_cb(wwan, &zh_wwan_param, NULL, 0200);
