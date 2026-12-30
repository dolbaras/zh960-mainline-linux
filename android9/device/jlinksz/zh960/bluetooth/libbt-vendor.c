/*
 * ZH960: libbt-vendor для MT6582 CONSYS. Контроллер доступен как /dev/stpbt (H4-кадры); открытие узла
 * включает BT-функцию WMT (прошивку заливает резидентный mtk_stp_launcher, запущенный сервисом zh960_consys).
 * Всё остальное (прошивка, питание, режим энергосбережения) драйвер делает сам — отвечаем успехом.
 */
#define LOG_TAG "libbt-vendor-zh960"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <log/log.h>
#include "bt_vendor_lib.h"

#define STPBT_DEV "/dev/stpbt"

static const bt_vendor_callbacks_t *cbacks;
static int bt_fd = -1;      /* /dev/stpbt */
static int hal_fd = -1;     /* конец socketpair, отданный стеку */
static int proxy_fd = -1;   /* второй конец, обслуживается потоком */
static int stop_pipe[2] = { -1, -1 };
static pthread_t proxy_thr;
static bool proxy_run;

struct deferred {
	cfg_result_cb cb;
	bt_vendor_op_result_t res;
};

static void *deferred_thread(void *arg)
{
	struct deferred *d = arg;

	usleep(20000);
	if (d->cb)
		d->cb(d->res);
	free(d);
	return NULL;
}

/* колбэки стека не должны вызываться из того же потока внутри op() */
static void call_later(cfg_result_cb cb, bt_vendor_op_result_t res)
{
	pthread_t t;
	struct deferred *d = malloc(sizeof(*d));

	if (!d)
		return;
	d->cb = cb;
	d->res = res;
	if (pthread_create(&t, NULL, deferred_thread, d)) {
		free(d);
		return;
	}
	pthread_detach(t);
}


/*
 * HAL (android.hardware.bluetooth@1.0-impl, H4Protocol) пишет тип пакета и тело ДВУМЯ write(), а /dev/stpbt требует
 * целый HCI-пакет за один write(). Поэтому стеку отдаём socketpair, а поток-прокси собирает пакеты и пишет их целиком.
 * В обратную сторону байты идут как есть (разбор потока делает HAL).
 */
static int h4_len(const uint8_t *p, int n)
{
	switch (p[0]) {
	case 0x01: return n < 4 ? 0 : 4 + p[3];
	case 0x02: return n < 5 ? 0 : 5 + (p[3] | (p[4] << 8));
	case 0x03: return n < 4 ? 0 : 4 + p[3];
	default: return -1;
	}
}

#ifdef ZH960_BT_TRACE
static void hexlog(const char *dir, const uint8_t *b, int n)
{
	char t[3 * 24 + 1];
	int i;

	for (i = 0; i < n && i < 24; i++)
		snprintf(t + 3 * i, 4, "%02x ", b[i]);
	t[3 * i] = 0;
	ALOGI("%s[%d] %s", dir, n, t);
}
#else
#define hexlog(d, b, n) do { } while (0)
#endif

static void *proxy_thread(void *arg)
{
	uint8_t acc[4096 + 8], buf[2048];
	int alen = 0;

	while (proxy_run) {
		struct pollfd p[3] = {
			{ .fd = proxy_fd, .events = POLLIN },
			{ .fd = bt_fd, .events = POLLIN },
			{ .fd = stop_pipe[0], .events = POLLIN },
		};
		if (poll(p, 3, -1) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (p[2].revents)
			break;
		if (p[0].revents & POLLIN) {
			int n = read(proxy_fd, acc + alen, sizeof(acc) - alen);

			if (n <= 0)
				break;
			alen += n;
			for (;;) {
				int pl = alen ? h4_len(acc, alen) : 0;

				if (pl < 0) {		/* потеря синхронизации: сбросить */
					ALOGE("bad H4 type 0x%02x", acc[0]);
					alen = 0;
					break;
				}
				if (pl == 0 || alen < pl)
					break;
				hexlog("TX", acc, pl);
				if (write(bt_fd, acc, pl) != pl)
					ALOGE("stpbt write: %d", errno);
				memmove(acc, acc + pl, alen - pl);
				alen -= pl;
			}
		} else if (p[0].revents & (POLLHUP | POLLERR)) {
			break;
		}
		if (p[1].revents & POLLIN) {
			int n = read(bt_fd, buf, sizeof(buf));

			if (n > 0) {
				int off = 0;

				/*
				 * Чип в Read Local Extended Features (страница 1) заявляет max_page=2, но на запрос страницы 2
				 * отвечает 0x30 — Bluedroid на этом падает (hci_packet_parser: stream != NULL). Страниц всего две (0,1).
				 */
				if (n >= 9 && buf[0] == 0x04 && buf[1] == 0x0e && buf[4] == 0x04 && buf[5] == 0x10 &&
				    buf[6] == 0x00 && buf[7] == 0x01 && buf[8] > 1)
					buf[8] = 1;
				/*
				 * Vendor-команда 0xFD53 (BLE vendor capabilities) → чип отвечает Command Status "unknown command";
				 * Bluedroid ждёт Command Complete и зависает на старте (BLE_START_TIMEOUT). Подменяем на Complete со статусом.
				 */
				if (n == 7 && buf[0] == 0x04 && buf[1] == 0x0f && buf[2] == 0x04 && buf[3] != 0x00 &&
				    buf[5] == 0x53 && buf[6] == 0xfd) {
					uint8_t st = buf[3], ncmd = buf[4];

					buf[1] = 0x0e;
					buf[2] = 0x04;
					buf[3] = ncmd;
					buf[4] = 0x53;
					buf[5] = 0xfd;
					buf[6] = st;
				}
				hexlog("RX", buf, n);
				while (off < n) {
					int w = write(proxy_fd, buf + off, n - off);

					if (w <= 0) {
						if (w < 0 && errno == EINTR)
							continue;
						goto out;
					}
					off += w;
				}
			} else if (n < 0 && errno != EAGAIN && errno != EINTR) {
				ALOGE("stpbt read: %d", errno);
				usleep(50000);
			}
		}
	}
out:
	return NULL;
}

static void proxy_stop(void)
{
	if (proxy_run) {
		proxy_run = false;
		write(stop_pipe[1], "x", 1);
		pthread_join(proxy_thr, NULL);
	}
	if (hal_fd >= 0) close(hal_fd);
	if (proxy_fd >= 0) close(proxy_fd);
	if (stop_pipe[0] >= 0) close(stop_pipe[0]);
	if (stop_pipe[1] >= 0) close(stop_pipe[1]);
	hal_fd = proxy_fd = stop_pipe[0] = stop_pipe[1] = -1;
	if (bt_fd >= 0) close(bt_fd);
	bt_fd = -1;
}

static int proxy_start(void)
{
	int sv[2];

	bt_fd = open(STPBT_DEV, O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (bt_fd < 0) {
		ALOGE("open(%s): %d", STPBT_DEV, errno);
		return -1;
	}
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) || pipe(stop_pipe)) {
		ALOGE("socketpair/pipe: %d", errno);
		close(bt_fd);
		bt_fd = -1;
		return -1;
	}
	hal_fd = sv[0];
	proxy_fd = sv[1];
	proxy_run = true;
	if (pthread_create(&proxy_thr, NULL, proxy_thread, NULL)) {
		proxy_run = false;
		proxy_stop();
		return -1;
	}
	return 0;
}

static int zh960_init(const bt_vendor_callbacks_t *p_cb, unsigned char *local_bdaddr)
{
	if (!p_cb)
		return -1;
	cbacks = p_cb;
	return 0;
}

static int zh960_op(bt_vendor_opcode_t opcode, void *param)
{
	switch (opcode) {
	case BT_VND_OP_POWER_CTRL:
		return 0;
	case BT_VND_OP_FW_CFG:
		call_later(cbacks->fwcfg_cb, BT_VND_OP_RESULT_SUCCESS);
		return 0;
	case BT_VND_OP_SCO_CFG:
		call_later(cbacks->scocfg_cb, BT_VND_OP_RESULT_SUCCESS);
		return 0;
	case BT_VND_OP_USERIAL_OPEN: {
		int *fds = param;

		if (hal_fd < 0 && proxy_start())
			return 0;
		for (int i = 0; i < CH_MAX; i++)
			fds[i] = hal_fd;
		return 1;
	}
	case BT_VND_OP_USERIAL_CLOSE:
		proxy_stop();
		return 0;
	case BT_VND_OP_GET_LPM_IDLE_TIMEOUT:
		if (param)
			*(uint32_t *)param = 250;
		return 0;
	case BT_VND_OP_LPM_SET_MODE:
		call_later(cbacks->lpm_cb, BT_VND_OP_RESULT_SUCCESS);
		return 0;
	case BT_VND_OP_LPM_WAKE_SET_STATE:
		return 0;
	case BT_VND_OP_SET_AUDIO_STATE:
		call_later(cbacks->audio_state_cb, BT_VND_OP_RESULT_SUCCESS);
		return 0;
	case BT_VND_OP_EPILOG:
		call_later(cbacks->epilog_cb, BT_VND_OP_RESULT_SUCCESS);
		return 0;
	default:
		return 0;
	}
}

static void zh960_cleanup(void)
{
	cbacks = NULL;
}

const bt_vendor_interface_t BLUETOOTH_VENDOR_LIB_INTERFACE = {
	sizeof(bt_vendor_interface_t),
	zh960_init,
	zh960_op,
	zh960_cleanup,
};
