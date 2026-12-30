/* ZH960 Recovery: меню на /dev/fb0 с управлением касанием и кнопками (VOL+/VOL− — выбор, питание — ввод).
 *
 * Запускается из initramfs (boot.sh) по удержанию VOL+/VOL− при включении, флагу /data/linux/recovery_mode,
 * неудаче монтирования /data или из Nura (`reboot-recovery`). Логика действий — в /etc/recovery.sh (busybox sh):
 *   recovery.sh menu       -> строки «метка<TAB>команда[<TAB>!]» (! = опасное действие, требует подтверждения)
 *   команда «@exit»        -> выйти из recovery (rc 0: boot.sh продолжает загрузку), «@reboot», «@poweroff»
 *   остальные команды      -> выполняются через sh -c, вывод идёт в журнал на экране
 *
 *   recovery --keys N      -> N десятых секунды опрашивает кнопки громкости; rc 10 = VOL+, 11 = VOL-, 1 = не нажаты
 *
 * Сборка: arm-linux-gnueabihf-gcc -static -Os -o recovery recovery.c
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <dirent.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <linux/reboot.h>
#include <sys/reboot.h>
#include "font10x18.h"

#define FW 10
#define FH 18
#define SC 2                    /* масштаб шрифта: 20×36 пикселей на символ */
#define CW (FW * SC)
#define CH (FH * SC)
#define MAXITEM 16
#define MAXLOG 64
#define LINEMAX 96

static int W, H, stride, bpp;
static unsigned char *fbmem;
static uint32_t *back;
static int fbfd;

struct item { char label[96]; char cmd[320]; int danger; };
static struct item items[MAXITEM];
static int nitems, sel;
static char logl[MAXLOG][LINEMAX];
static int nlog;
static int ev_fds[16], ev_idx[16], nev, touch_fd = -1;
static char ev_open[32];            /* какие /dev/input/eventN уже открыты (пересканируем: устройства могут появиться позже) */
static int tx_min, tx_max, ty_min, ty_max, tx, ty, touching;
struct trange { int fd, x0, x1, y0, y1; } tr[16];   /* диапазоны осей каждого сенсорного устройства */
static int ntr;
static int ptx = -1, pty = -1;
static char status[128];
static int confirm_idx = -1;

#define COL_BG   0x00101820
#define COL_BTN  0x00263a52
#define COL_SEL  0x002f7fd0
#define COL_DNG  0x00a03030
#define COL_TXT  0x00f0f0f0
#define COL_DIM  0x008898a8
#define COL_OK   0x0060d070

static void px_rect(int x, int y, int w, int h, uint32_t c)
{
	for (int j = y; j < y + h && j < H; j++) {
		if (j < 0) continue;
		for (int i = x; i < x + w && i < W; i++)
			if (i >= 0) back[j * W + i] = c;
	}
}

static void px_char(int x, int y, unsigned char ch, uint32_t c)
{
	const unsigned char *g = font10x18 + ch * 36;
	for (int r = 0; r < FH; r++) {
		unsigned bits = (g[2 * r] << 8) | g[2 * r + 1];
		for (int k = 0; k < FW; k++)
			if (bits & (0x8000 >> k))
				px_rect(x + k * SC, y + r * SC, SC, SC, c);
	}
}

static void px_text(int x, int y, const char *s, uint32_t c)
{
	for (; *s; s++, x += CW) px_char(x, y, (unsigned char)*s, c);
}

static void flip(void)
{
	if (bpp == 32) {
		for (int j = 0; j < H; j++) memcpy(fbmem + j * stride, back + j * W, W * 4);
	} else {                                /* RGB565 */
		for (int j = 0; j < H; j++) {
			uint16_t *d = (uint16_t *)(fbmem + j * stride);
			for (int i = 0; i < W; i++) {
				uint32_t p = back[j * W + i];
				d[i] = ((p >> 8) & 0xf800) | ((p >> 5) & 0x7e0) | ((p >> 3) & 0x1f);
			}
		}
	}
}

static void rd(const char *path, char *out, size_t n)
{
	FILE *f = fopen(path, "r");
	out[0] = 0;
	if (f) { if (!fgets(out, n, f)) out[0] = 0; fclose(f); }
	out[strcspn(out, "\n")] = 0;
}

static void update_status(void)
{
	char cap[16], st[32], ip[32] = "no network";
	rd("/sys/class/power_supply/battery/capacity", cap, sizeof cap);
	rd("/sys/class/power_supply/battery/status", st, sizeof st);
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s >= 0) {
		struct ifreq ifr; memset(&ifr, 0, sizeof ifr);
		strcpy(ifr.ifr_name, "usb0");
		if (ioctl(s, SIOCGIFADDR, &ifr) == 0)
			snprintf(ip, sizeof ip, "usb0 %s", inet_ntoa(((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr));
		close(s);
	}
	snprintf(status, sizeof status, "Batt %s%% %s | %s", cap, st, ip);
}

static void draw(void)
{
	int cols = W / CW;
	px_rect(0, 0, W, H, COL_BG);
	px_text(20, 16, "ZH960 RECOVERY", COL_TXT);
	px_text(20, 16 + CH + 4, status, COL_DIM);
	int y0 = 16 + 2 * CH + 24, ih = CH + 36, gap = 10;
	for (int i = 0; i < nitems; i++) {
		int y = y0 + i * (ih + gap);
		uint32_t c = (i == sel) ? COL_SEL : COL_BTN;
		if (items[i].danger && i == confirm_idx) c = COL_DNG;
		px_rect(16, y, W - 32, ih, c);
		char lab[128];
		if (i == confirm_idx) snprintf(lab, sizeof lab, "CONFIRM? %s", items[i].label);
		else snprintf(lab, sizeof lab, "%s", items[i].label);
		lab[cols - 4 > 0 ? cols - 4 : 0] = 0;
		px_text(32, y + (ih - CH) / 2, lab, COL_TXT);
	}
	int ly = y0 + nitems * (ih + gap) + 8;
	int lines = (H - ly - CH - 16) / (CH + 2);
	if (lines > MAXLOG) lines = MAXLOG;
	int first = nlog > lines ? nlog - lines : 0;
	for (int i = first; i < nlog; i++) {
		char t[LINEMAX]; snprintf(t, sizeof t, "%s", logl[i % MAXLOG]);
		t[cols - 2 > 0 ? cols - 2 : 0] = 0;
		px_text(16, ly + (i - first) * (CH + 2), t, COL_DIM);
	}
	char foot[128];
	snprintf(foot, sizeof foot, "VOL+/- move, POWER select | touch %d,%d", ptx, pty);
	foot[cols - 1] = 0;
	px_text(8, H - CH - 8, foot, COL_DIM);
	flip();
}

static void logline(const char *s)
{
	snprintf(logl[nlog % MAXLOG], LINEMAX, "%s", s);
	nlog++;
}

/* многострочный вывод с переносом по ширине экрана */
static void logwrap(const char *s)
{
	int cols = W / CW - 2, n = strlen(s);
	if (n == 0) { logline(""); return; }
	for (int i = 0; i < n; i += cols) {
		char t[LINEMAX]; int l = n - i > cols ? cols : n - i;
		if (l > LINEMAX - 1) l = LINEMAX - 1;
		memcpy(t, s + i, l); t[l] = 0;
		logline(t);
	}
}

static int need_draw = 1;

/* устройство исчезло (uinput уничтожен, USB-клавиатура вынута): иначе poll() возвращает POLLHUP без конца и процесс крутится на 100 % */
static void drop_input(int k)
{
	close(ev_fds[k]);
	ev_open[ev_idx[k]] = 0;
	for (int i = 0; i < ntr; i++)
		if (tr[i].fd == ev_fds[k]) { tr[i] = tr[--ntr]; break; }
	for (int i = k; i < nev - 1; i++) { ev_fds[i] = ev_fds[i + 1]; ev_idx[i] = ev_idx[i + 1]; }
	nev--;
}

static void open_inputs(void)
{
	char p[64];
	for (int i = 0; i < 32 && nev < 16; i++) {
		if (ev_open[i]) continue;
		snprintf(p, sizeof p, "/dev/input/event%d", i);
		int fd = open(p, O_RDONLY | O_NONBLOCK);
		if (fd < 0) continue;
		ev_open[i] = 1;
		unsigned char abs[(ABS_MAX + 8) / 8] = {0};
		ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
		if ((abs[ABS_MT_POSITION_X / 8] >> (ABS_MT_POSITION_X % 8)) & 1 && ntr < 16) {
			struct input_absinfo a;
			tr[ntr].fd = fd;
			ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &a); tr[ntr].x0 = a.minimum; tr[ntr].x1 = a.maximum;
			ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &a); tr[ntr].y0 = a.minimum; tr[ntr].y1 = a.maximum;
			ntr++;
			touch_fd = fd;
		}
		ev_idx[nev] = i;
		ev_fds[nev++] = fd;
	}
}

static int volkey_pressed(void)
{
	unsigned char keys[KEY_MAX / 8 + 1];
	for (int i = 0; i < nev; i++) {
		memset(keys, 0, sizeof keys);
		if (ioctl(ev_fds[i], EVIOCGKEY(sizeof keys), keys) < 0) continue;
		if ((keys[KEY_VOLUMEUP / 8] >> (KEY_VOLUMEUP % 8)) & 1)
			return 1;
		if ((keys[KEY_VOLUMEDOWN / 8] >> (KEY_VOLUMEDOWN % 8)) & 1)
			return 2;
	}
	return 0;
}

static int load_menu(void)
{
	nitems = 0;
	FILE *p = popen("/bin/busybox sh /etc/recovery.sh menu 2>/dev/null", "r");
	if (!p) return -1;
	char line[512];
	while (nitems < MAXITEM && fgets(line, sizeof line, p)) {
		line[strcspn(line, "\n")] = 0;
		char *t1 = strchr(line, '\t');
		if (!t1) continue;
		*t1++ = 0;
		char *t2 = strchr(t1, '\t');
		struct item *it = &items[nitems];
		it->danger = 0;
		if (t2) { *t2++ = 0; it->danger = (*t2 == '!'); }
		snprintf(it->label, sizeof it->label, "%s", line);
		snprintf(it->cmd, sizeof it->cmd, "%s", t1);
		nitems++;
	}
	pclose(p);
	if (sel >= nitems) sel = nitems ? nitems - 1 : 0;
	return nitems;
}

static void finish_fb(void)
{
	int t = open("/dev/tty0", O_RDWR);
	if (t >= 0) { ioctl(t, KDSETMODE, KD_TEXT); close(t); }
}

static int run_cmd(const char *cmd)
{
	int pfd[2];
	if (pipe(pfd)) return -1;
	pid_t pid = fork();
	if (pid == 0) {
		setsid();
		dup2(pfd[1], 1); dup2(pfd[1], 2); close(pfd[0]); close(pfd[1]);
		execl("/bin/busybox", "sh", "-c", cmd, (char *)NULL);
		_exit(127);
	}
	close(pfd[1]);
	nlog = 0;
	logwrap("> running (POWER = cancel)");
	char acc[512]; int al = 0;
	int cancelled = 0, alive = 1;
	while (alive) {
		struct pollfd p[18]; int n = 0;
		p[n].fd = pfd[0]; p[n].events = POLLIN; n++;
		for (int i = 0; i < nev; i++) { p[n].fd = ev_fds[i]; p[n].events = POLLIN; n++; }
		int r = poll(p, n, 500);
		int dirty = 0;
		if (r > 0 && (p[0].revents & (POLLIN | POLLHUP))) {
			char buf[256];
			ssize_t k = read(pfd[0], buf, sizeof buf);
			if (k <= 0) alive = 0;
			for (ssize_t i = 0; i < k; i++) {
				char c = buf[i];
				if (c == '\n' || c == '\r' || al >= (int)sizeof acc - 1) {
					acc[al] = 0; if (al || c == '\n') logwrap(acc); al = 0; dirty = 1;
				} else acc[al++] = c;
			}
		}
		for (int i = nev - 1; i >= 0; i--) {
			struct input_event e;
			if (p[1 + i].revents & (POLLERR | POLLHUP | POLLNVAL)) { drop_input(i); continue; }
			if (!(p[1 + i].revents & POLLIN)) continue;
			while (read(ev_fds[i], &e, sizeof e) == (ssize_t)sizeof e)
				if (e.type == EV_KEY && e.code == KEY_POWER && e.value == 1 && !cancelled) {
					cancelled = 1; kill(-pid, SIGTERM); logwrap("> cancelled");
					dirty = 1;
				}
		}
		if (dirty) { update_status(); draw(); }
		need_draw = 1;
	}
	close(pfd[0]);
	int st = 0;
	waitpid(pid, &st, 0);
	if (al) { acc[al] = 0; logwrap(acc); }
	char t[64];
	int rc = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
	snprintf(t, sizeof t, "> done, rc=%d", rc);
	logwrap(t);
	return rc;
}

static void activate(int i)
{
	struct item *it = &items[i];
	if (it->danger && confirm_idx != i) { confirm_idx = i; return; }
	confirm_idx = -1;
	if (!strcmp(it->cmd, "@reboot")) { sync(); finish_fb(); reboot(RB_AUTOBOOT); return; }
	if (!strcmp(it->cmd, "@poweroff")) { sync(); finish_fb(); reboot(RB_POWER_OFF); return; }
	if (!strncmp(it->cmd, "@exit", 5)) { finish_fb(); exit(0); }
	if (run_cmd(it->cmd) == 42) { sync(); finish_fb(); exit(0); }   /* 42 = продолжить загрузку выбранной ОС */
	load_menu();
}

static int hit_item(int x, int y)
{
	int y0 = 16 + 2 * CH + 24, ih = CH + 36, gap = 10;
	if (x < 16 || x > W - 16) return -1;
	for (int i = 0; i < nitems; i++) {
		int yy = y0 + i * (ih + gap);
		if (y >= yy && y < yy + ih) return i;
	}
	return -1;
}

static int is_touch_fd(int fd)
{
	for (int i = 0; i < ntr; i++)
		if (tr[i].fd == fd) { tx_min = tr[i].x0; tx_max = tr[i].x1; ty_min = tr[i].y0; ty_max = tr[i].y1; return 1; }
	return 0;
}

static void touch_release(void)
{
	if (!touching) return;
	touching = 0;
	ptx = (long long)(tx - tx_min) * W / (tx_max - tx_min + 1);
	pty = (long long)(ty - ty_min) * H / (ty_max - ty_min + 1);
	int h = hit_item(ptx, pty);
	if (h >= 0) { if (h != sel) confirm_idx = -1; sel = h; activate(h); }
}

static void handle_event(struct input_event *e, int fd)
{
	if (e->type == EV_KEY && (e->code == KEY_VOLUMEUP || e->code == KEY_VOLUMEDOWN || e->code == KEY_POWER)) {
		if (e->value != 1 || !nitems) return;
		if (e->code == KEY_VOLUMEUP) { sel = (sel + nitems - 1) % nitems; confirm_idx = -1; }
		else if (e->code == KEY_VOLUMEDOWN) { sel = (sel + 1) % nitems; confirm_idx = -1; }
		else activate(sel);
	} else if (is_touch_fd(fd)) {
		if (e->type == EV_ABS && e->code == ABS_MT_POSITION_X) { tx = e->value; touching = 1; }
		else if (e->type == EV_ABS && e->code == ABS_MT_POSITION_Y) { ty = e->value; touching = 1; }
		else if (e->type == EV_ABS && e->code == ABS_MT_TRACKING_ID) {
			if (e->value >= 0) touching = 1; else touch_release();
		} else if (e->type == EV_KEY && e->code == BTN_TOUCH && e->value == 0) touch_release();
	}
}

int main(int argc, char **argv)
{
	if (argc >= 3 && !strcmp(argv[1], "--keys")) {
		open_inputs();
		int n = atoi(argv[2]);
		for (int i = 0; i <= n; i++) {
			int k = volkey_pressed();
			if (k) return 9 + k;	/* 10 = VOL+, 11 = VOL- */
			usleep(100000);
		}
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);
	fbfd = open("/dev/fb0", O_RDWR);
	if (fbfd < 0) { perror("fb0"); return 2; }
	struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
	ioctl(fbfd, FBIOGET_VSCREENINFO, &v); ioctl(fbfd, FBIOGET_FSCREENINFO, &f);
	W = v.xres; H = v.yres; bpp = v.bits_per_pixel; stride = f.line_length;
	fbmem = mmap(NULL, stride * v.yres_virtual, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
	back = malloc(W * H * 4);
	if (fbmem == MAP_FAILED || !back) return 3;
	int t = open("/dev/tty0", O_RDWR);
	if (t >= 0) { ioctl(t, KDSETMODE, KD_GRAPHICS); close(t); }
	open_inputs();
	update_status();
	if (load_menu() <= 0) {
		logwrap("menu failed to load (/etc/recovery.sh menu)");
		items[0] = (struct item){ "Reboot", "@reboot", 0 }; nitems = 1;
	}
	time_t last = 0;
	for (;;) {
		if (need_draw) { draw(); need_draw = 0; }
		struct pollfd p[16];
		for (int i = 0; i < nev; i++) { p[i].fd = ev_fds[i]; p[i].events = POLLIN; p[i].revents = 0; }
		int r = poll(p, nev, 3000);
		if (r > 0) {
			for (int i = nev - 1; i >= 0; i--) {
				struct input_event e;
				if (p[i].revents & (POLLERR | POLLHUP | POLLNVAL)) { drop_input(i); continue; }
				if (!(p[i].revents & POLLIN)) continue;
				while (read(ev_fds[i], &e, sizeof e) == (ssize_t)sizeof e)
					handle_event(&e, ev_fds[i]);
				need_draw = 1;
			}
		}
		if (time(NULL) - last >= 3) {
			char old[sizeof status];
			memcpy(old, status, sizeof status);
			update_status(); open_inputs(); last = time(NULL);
			if (memcmp(old, status, sizeof status)) need_draw = 1;
		}
	}
}
