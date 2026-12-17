// SPDX-License-Identifier: GPL-2.0
/*
 * ZH960: OTG-роль для musb (MT6582). Аппаратные факты — из стокового ядра (mt65xx_usb20_vbus, usb_iddig):
 *   ID-пин  = GPIO17 (EINT, подтяжка вверх, 0 = OTG-кабель → хост);
 *   VBUS    = GPIO12 (выход, 1 = включить 5 В на разъёме).
 * Что делает: опрос ID (дребезг 3×250 мс) → usb_role_switch_set_role(HOST/DEVICE) у musb; в режиме «хост» сам даёт VBUS,
 * если на разъёме нет внешних 5 В (CHRDET): OTG-кабель с питанием (Y) → хост без нашего VBUS, планшет питается снаружи.
 * Пока мы сами питаем порт, зарядка батареи отключена (charge_behaviour = inhibit-charge), иначе зарядник питался бы от нашего же буста.
 * Ручное управление: /sys/devices/platform/.../mode = auto | host | device. Ручной host при внешнем VBUS (кабель к ПК) отклоняется.
 * Загрузка всегда в device (USB-сеть 10.55.0.2 работает как раньше).
 */
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/usb/role.h>
#include <linux/workqueue.h>

#define POLL_MS		250
#define DEBOUNCE	3

struct zh960_otg {
	struct device *dev;
	struct gpio_desc *id, *vbus;
	struct usb_role_switch *sw;
	struct fwnode_handle *usb_fwnode;
	struct delayed_work work;
	enum usb_role role;
	int pending, pend_cnt;
	int force;		/* -1 auto, 0 device, 1 host */
	bool vbus_ours;
};

static bool ext_vbus(void)
{
	struct power_supply *ps = power_supply_get_by_name("charger");
	union power_supply_propval v = {};
	bool on = false;

	if (ps) {
		if (!power_supply_get_property(ps, POWER_SUPPLY_PROP_ONLINE, &v))
			on = v.intval;
		power_supply_put(ps);
	}
	return on;
}

static void set_inhibit(bool on)
{
	struct power_supply *ps = power_supply_get_by_name("battery");
	union power_supply_propval v = { .intval = on ? POWER_SUPPLY_CHARGE_BEHAVIOUR_INHIBIT_CHARGE : POWER_SUPPLY_CHARGE_BEHAVIOUR_AUTO };

	if (ps) {
		power_supply_set_property(ps, POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR, &v);
		power_supply_put(ps);
	}
}

static int go_host(struct zh960_otg *o)
{
	bool ext = ext_vbus();
	int ret;

	if (!ext) {
		set_inhibit(true);
		gpiod_set_value_cansleep(o->vbus, 1);
		msleep(60);
		o->vbus_ours = true;
	} else if (o->force == 1) {
		dev_warn(o->dev, "на разъёме внешние 5 В (кабель к ПК/зарядке?) — ручной host отклонён\n");
		return -EBUSY;
	}
	ret = usb_role_switch_set_role(o->sw, USB_ROLE_HOST);
	if (ret) {
		gpiod_set_value_cansleep(o->vbus, 0);
		if (o->vbus_ours)
			set_inhibit(false);
		o->vbus_ours = false;
		return ret;
	}
	dev_info(o->dev, "роль: HOST (%s)\n", o->vbus_ours ? "VBUS даёт планшет" : "питание снаружи");
	return 0;
}

static int go_device(struct zh960_otg *o)
{
	int ret = usb_role_switch_set_role(o->sw, USB_ROLE_DEVICE);

	if (o->vbus_ours) {
		gpiod_set_value_cansleep(o->vbus, 0);
		set_inhibit(false);
		o->vbus_ours = false;
	}
	dev_info(o->dev, "роль: DEVICE\n");
	return ret;
}

static void otg_work(struct work_struct *w)
{
	struct zh960_otg *o = container_of(w, struct zh960_otg, work.work);
	enum usb_role want;

	if (!o->sw) {
		o->sw = usb_role_switch_find_by_fwnode(o->usb_fwnode);
		if (o->sw) {
			dev_info(o->dev, "musb найден, стартовая роль DEVICE\n");
			go_device(o);
			o->role = USB_ROLE_DEVICE;
		}
		schedule_delayed_work(&o->work, msecs_to_jiffies(o->sw ? POLL_MS : 1000));
		return;
	}
	if (o->force >= 0)
		want = o->force ? USB_ROLE_HOST : USB_ROLE_DEVICE;
	else
		want = gpiod_get_value_cansleep(o->id) ? USB_ROLE_HOST : USB_ROLE_DEVICE;

	if (want == o->role) {
		o->pend_cnt = 0;
	} else if (o->force >= 0 || (want == o->pending && ++o->pend_cnt >= DEBOUNCE)) {
		int ret = want == USB_ROLE_HOST ? go_host(o) : go_device(o);

		if (!ret)
			o->role = want;
		else if (o->force >= 0)
			o->force = -1;		/* не удалось — вернуться в авто */
		o->pend_cnt = 0;
	} else if (want != o->pending) {
		o->pending = want;
		o->pend_cnt = 1;
	}
	schedule_delayed_work(&o->work, msecs_to_jiffies(POLL_MS));
}

static ssize_t mode_show(struct device *dev, struct device_attribute *a, char *buf)
{
	struct zh960_otg *o = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s (роль: %s, VBUS наш: %d)\n", o->force < 0 ? "auto" : o->force ? "host" : "device",
			  o->role == USB_ROLE_HOST ? "host" : "device", o->vbus_ours);
}

static ssize_t mode_store(struct device *dev, struct device_attribute *a, const char *buf, size_t n)
{
	struct zh960_otg *o = dev_get_drvdata(dev);

	if (sysfs_streq(buf, "auto"))
		o->force = -1;
	else if (sysfs_streq(buf, "host"))
		o->force = 1;
	else if (sysfs_streq(buf, "device"))
		o->force = 0;
	else
		return -EINVAL;
	mod_delayed_work(system_wq, &o->work, 0);
	return n;
}
static DEVICE_ATTR_RW(mode);

static int zh960_otg_probe(struct platform_device *pdev)
{
	struct zh960_otg *o;
	struct device_node *usb;

	o = devm_kzalloc(&pdev->dev, sizeof(*o), GFP_KERNEL);
	if (!o)
		return -ENOMEM;
	o->dev = &pdev->dev;
	o->force = -1;
	o->role = USB_ROLE_NONE;
	o->id = devm_gpiod_get(&pdev->dev, "id", GPIOD_IN);
	if (IS_ERR(o->id))
		return dev_err_probe(&pdev->dev, PTR_ERR(o->id), "id-gpios\n");
	o->vbus = devm_gpiod_get(&pdev->dev, "vbus", GPIOD_OUT_LOW);
	if (IS_ERR(o->vbus))
		return dev_err_probe(&pdev->dev, PTR_ERR(o->vbus), "vbus-gpios\n");
	usb = of_parse_phandle(pdev->dev.of_node, "usb-controller", 0);
	if (!usb)
		return dev_err_probe(&pdev->dev, -EINVAL, "usb-controller\n");
	o->usb_fwnode = of_fwnode_handle(usb);
	platform_set_drvdata(pdev, o);
	device_create_file(&pdev->dev, &dev_attr_mode);
	INIT_DELAYED_WORK(&o->work, otg_work);
	schedule_delayed_work(&o->work, msecs_to_jiffies(1000));
	return 0;
}

static void zh960_otg_remove(struct platform_device *pdev)
{
	struct zh960_otg *o = platform_get_drvdata(pdev);

	cancel_delayed_work_sync(&o->work);
	if (o->vbus_ours) {
		gpiod_set_value_cansleep(o->vbus, 0);
		set_inhibit(false);
	}
	if (o->sw)
		usb_role_switch_put(o->sw);
}

static const struct of_device_id zh960_otg_of[] = { { .compatible = "jlinksz,zh960-otg" }, { } };
MODULE_DEVICE_TABLE(of, zh960_otg_of);

static struct platform_driver zh960_otg_driver = {
	.probe = zh960_otg_probe,
	.remove = zh960_otg_remove,
	.driver = { .name = "zh960-otg", .of_match_table = zh960_otg_of },
};
module_platform_driver(zh960_otg_driver);
MODULE_DESCRIPTION("ZH960 USB OTG: ID pin, VBUS drive, role switch");
MODULE_LICENSE("GPL");
