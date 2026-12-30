/* PID 1 для bring-up ZH960.
 *  - кормит watchdog через /dev/watchdog HOLD_SECONDS секунд, затем перестаёт -> сброс -> Android;
 *  - печатает прогресс на консоль (fbcon);
 *  - когда появляется eMMC, пишет dmesg в раздел expdb (ТОЛЬКО туда: смещение/размер зашиты ниже) —
 *    из Android читается: dd if=/dev/block/mmcblk0 bs=512 skip=$((0x18480000/512)) | strings. */
#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mount.h>
#include <sys/ioctl.h>
#include <sys/utsname.h>
#include <linux/fs.h>
#include "mbr0.h"
#include <sys/syscall.h>
#include <sys/mman.h>

#ifndef HOLD_SECONDS
#define HOLD_SECONDS 90
#endif
#ifndef REPORT_AT
#define REPORT_AT    30
#endif
static volatile int *stage;   /* общая память: 0 старт, 1 нашли /dev/mmcblk0, 2 size, 3 mbr прочитан, 4+ dump (4+8+rc) */
#define EXPDB_OFF  0x19000000ULL     /* ФИЗИЧЕСКИЙ адрес expdb: Android-адрес 0x18480000 + 0xb80000 (сдвиг проверен: сектор 0 Android-образа лежит по физ. 0xb80000) */
#define EXPDB_SIZE 0x00a00000ULL     /* 10 МиБ */
#define LOGMAX     (256 * 1024)

static char logbuf[LOGMAX + 1024];

static size_t read_kmsg(char *out, size_t max)
{
	int fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
	size_t n = 0;
	if (fd < 0) return 0;
	for (;;) {
		ssize_t r = read(fd, out + n, max - n > 4096 ? 4096 : max - n);
		if (r < 0 && errno == EPIPE) continue;       /* запись потеряна — читаем дальше */
		if (r <= 0) break;
		n += r;
		if (n + 4096 > max) break;
	}
	close(fd);
	return n;
}

/* пишет [magic|len|seq][текст] в expdb; возвращает 0 при успехе */
static int dump_to_expdb(int seq, const char *extra)
{
#ifdef NO_DUMP
	(void)seq; (void)extra; return 0;
#endif
	int fd = open("/dev/mmcblk0", O_RDWR | O_SYNC);
	if (fd < 0) return -1;
	size_t n = snprintf(logbuf + 16, sizeof(logbuf) - 16, "%s\n", extra);
	n += read_kmsg(logbuf + 16 + n, LOGMAX - n);
	memcpy(logbuf, "ZH960LG1", 8);
	uint32_t len = n, sq = seq;
	memcpy(logbuf + 8, &len, 4); memcpy(logbuf + 12, &sq, 4);
	size_t total = (16 + n + 511) & ~(size_t)511;
	memset(logbuf + 16 + n, 0, total - 16 - n);
	if (total > EXPDB_SIZE) { close(fd); return -2; }
	ssize_t w = pwrite(fd, logbuf, total, EXPDB_OFF);
	fsync(fd);
	close(fd);
	return w == (ssize_t)total ? 0 : -3;
}


/* Диагностика без экрана: битовая карта признаков из dmesg + состояние /dev, отдаём через reboot(0x5a48aaaa) -> r11/sp -> AEE reboot-reason */
#if defined(KEY_MMC0)
#define TEXT_KEY "mmc0:"
#elif defined(KEY_MSDC)
#define TEXT_KEY "msdc"
#elif defined(KEY_ERR)
#define TEXT_KEY "error"
#endif
#ifndef TEXT_KEY
#define TEXT_KEY "11230000"
#endif
#ifndef LINE_IDX
#define LINE_IDX 0
#endif
/* режим текста: 8 символов сообщения после «": "» в LINE_IDX-й строке kmsg, содержащей TEXT_KEY; OFFSET — сдвиг в сообщении */
#ifndef TEXT_OFF
#define TEXT_OFF 0
#endif
static void report_text(int part)
{
	size_t n = read_kmsg(logbuf, LOGMAX); logbuf[n] = 0;
	char *p = logbuf, out[9] = "NOTFOUND";
	int idx = 0;
	while ((p = strstr(p, TEXT_KEY))) {
		char *q = strstr(p, ": ");
		char *eol = strchr(p, '\n');
		if (q && eol && q < eol && idx++ == LINE_IDX) {
			memset(out, ' ', 8); out[8] = 0;
			q += 2 + TEXT_OFF + 8 * part;
			for (int i = 0; i < 8 && q + i < eol; i++) out[i] = q[i];
			break;
		}
		p += 8;
	}
	unsigned w1, w2; memcpy(&w1, out, 4); memcpy(&w2, out + 4, 4);
	syscall(SYS_reboot, 0x1234, w2, 0x5a48aaaa, w1);
	for (;;) sleep(1);
}

static void report_and_hang(int rc_dump)
{
#ifdef REPORT_FIND
	syscall(SYS_reboot, 0x1234, (unsigned)stage[6], 0x5a48aaaa, (unsigned)stage[5]);
	for (;;) sleep(1);
#endif
#ifdef REPORT_IO
	syscall(SYS_reboot, 0x1234, (unsigned)stage[4], 0x5a48aaaa, (unsigned)((stage[1] & 0xffff) | ((stage[2] & 0xffff) << 16)));
	for (;;) sleep(1);
#endif
#ifdef REPORT_TEXT
	report_text(rc_dump);
#endif
	static const char *pat[] = { "msdc", "mmc0:", "new high speed MMC", "mmcblk0:", "failed", "imeout", "CRC", "-110", "-22", "-517",
		"deferred", "BUG", "WARNING", "Oops", "ioremap", "clk", "mmc_host", "11230000", "irq", "Unable", NULL };
	size_t n = read_kmsg(logbuf, LOGMAX);
	logbuf[n] = 0;
	unsigned a = 0;
	for (int i = 0; pat[i]; i++) if (strstr(logbuf, pat[i])) a |= 1u << i;
	int e = 0; int m = open("/dev/mmcblk0", O_RDONLY); if (m < 0) e = errno; else close(m);
	unsigned b = (access("/sys/class/mmc_host/mmc0", F_OK) == 0) | ((m >= 0) << 1) | ((rc_dump == 0) << 2)
		   | ((unsigned)(e & 0xff) << 8) | (((unsigned)(*stage) & 0xff) << 16) | (((n >> 8) & 0xfff) << 20);
	syscall(SYS_reboot, 0x1234, b, 0x5a48aaaa, a);
	for (;;) sleep(1);
}


#ifdef ROOTFS_BOOT
/* Защита загрузки Android (docs/ANDROID9.md): boot.sh кладёт в /data/linux/android_guard крайний срок (секунды uptime).
 * Пока Android не создаст /data/linux/android_ok (после sys.boot_completed), по истечении срока WDT перестаёт
 * кормиться -> сброс -> загрузчик -> флаг android_mode уже снят -> грузится Nura. /data виден кормильцу и после switch_root. */
#include <time.h>
#include <sys/stat.h>
static int android_guard_expired(void)
{
	FILE *f = fopen("/data/linux/android_guard", "r");
	long deadline = 0;
	struct timespec ts;
	if (!f) return 0;
	if (fscanf(f, "%ld", &deadline) != 1) deadline = 0;
	fclose(f);
	if (deadline <= 0) return 0;
	clock_gettime(CLOCK_BOOTTIME, &ts);
	if (access("/data/linux/android_ok", F_OK) == 0) {
		/* Android загрузился: при флаге android_watch следим за меткой android_alive (аптайм, её пишет zh960_alive каждые 10 с,
		 * и только пока есть связь с ПК/роутером). Метка старше 300 с -> зависший/потерянный Android -> сброс -> Nura. */
		long alive = 0;
		if (access("/data/linux/android_watch", F_OK) != 0) return 0;
		FILE *a = fopen("/data/linux/android_alive", "r");
		if (!a) {
			/* метки нет совсем (связь пропала до первой записи): считаем от времени создания android_ok */
			struct stat sb;
			if (stat("/data/linux/android_ok", &sb) != 0 || time(NULL) - sb.st_mtime <= 420) return 0;
			FILE *m2 = fopen("/data/linux/android_failed", "w");
			if (m2) { fprintf(m2, "watch: нет android_alive\n"); fclose(m2); sync(); }
			return 1;
		}
		if (fscanf(a, "%ld", &alive) != 1) alive = 0;
		fclose(a);
		if (alive <= 0 || ts.tv_sec - alive <= 300) return 0;
		FILE *m = fopen("/data/linux/android_failed", "w");
		if (m) { fprintf(m, "watch: boottime=%ld alive=%ld\n", (long)ts.tv_sec, alive); fclose(m); sync(); }
		return 1;
	}
	if (ts.tv_sec <= deadline) return 0;
	FILE *m = fopen("/data/linux/android_failed", "w");   /* для следующей загрузки: отметка, что Android не стартовал */
	if (m) { fprintf(m, "boottime=%ld deadline=%ld\n", (long)ts.tv_sec, deadline); fclose(m); sync(); }
	return 1;
}
#endif

int main(void)
{
	char info[512];
	mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
	mount("proc", "/proc", "proc", 0, NULL);
	mount("sysfs", "/sys", "sysfs", 0, NULL);
	int fd = open("/dev/tty0", O_RDWR);
	if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
	setvbuf(stdout, NULL, _IONBF, 0);
	struct utsname u; uname(&u);
	printf("\n=== ZH960: init alive (PID 1), kernel %s ===\n", u.release);
	int wfd = open("/dev/watchdog", O_WRONLY);
	printf("/dev/watchdog: %s\n", wfd >= 0 ? "open ok" : strerror(errno));

	stage = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	*stage = 0;
#ifndef ROOTFS_BOOT
	if (fork() == 0) {                       /* C: сеть по USB-гаджету + telnetd (busybox) */
		static char *const argv[] = { "/bin/busybox", "sh", "/etc/net.sh", NULL };
		execv(argv[0], argv);
		_exit(1);
	}
#endif
	if (fork() == 0) {                       /* A: работа с eMMC — может зависнуть, это не страшно */
		char info[512] = "";
		int seq = 0;
		for (;;) {
			int m = open("/dev/mmcblk0", O_RDONLY);
			if (m >= 0) {
				*stage = 1;
				unsigned long long sz = 0; unsigned char mbr[512];
				ioctl(m, BLKGETSIZE64, &sz); *stage = 2; stage[1] = (int)(sz >> 20);
				ssize_t r = pread(m, mbr, 512, 0); *stage = 3; stage[2] = mbr[510] | (mbr[511] << 8);
				snprintf(info, sizeof(info), "mmcblk0 size=%llu mbr_read=%zd sig=%02x%02x", sz, r, mbr[510], mbr[511]);
				printf("%s\n", info);
				close(m);
				break;
			}
			sleep(1);
		}
#ifdef FIND_MBR
		{   /* только чтение: ищем физическое смещение, где лежит сектор 0 Android-образа (REF0) */
			int d = open("/dev/mmcblk0", O_RDONLY);
			long long found = -1;
			static unsigned char chunk[1 << 20];
			for (long long off = 0; d >= 0 && off < (64LL << 20) && found < 0; off += sizeof(chunk)) {
				if (pread(d, chunk, sizeof(chunk), off) != (ssize_t)sizeof(chunk)) { found = -2; break; }
				for (int k = 0; k < (int)sizeof(chunk); k += 512)
					if (memcmp(chunk + k, REF0, 512) == 0) { found = off + k; break; }
			}
			stage[5] = (int)(found / 512);   /* сектор (или -1/-2: -1 не найден, -2 ошибка чтения) */
			stage[6] = 1;
		}
		for (;;) sleep(60);
#endif
		for (;;) {
#ifdef ROOTFS_BOOT
			if (seq >= 24) _exit(0);         /* в рабочем режиме пишем журнал в expdb только первые ~2 минуты */
#endif
			int rc = dump_to_expdb(++seq, info);
			*stage = 4 + 8 + rc;             /* rc: 0 ok, -1..-3 ошибки */
			{   /* read-back мимо кэша */
				void *buf; int d = open("/dev/mmcblk0", O_RDONLY | O_DIRECT);
				if (d >= 0 && posix_memalign(&buf, 4096, 4096) == 0) {
					ssize_t r2 = pread(d, buf, 4096, EXPDB_OFF);
					stage[4] = *(int *)buf;
					stage[3] = (r2 == 4096) ? (memcmp(buf, "ZH960LG1", 8) == 0 ? 1 : 2) : 3;   /* 1 совпало, 2 не совпало, 3 ошибка чтения */
					free(buf);
				} else stage[3] = 4;
				if (d >= 0) close(d);
			}
			printf("dmesg -> expdb rc=%d seq=%d\n", rc, seq);
			sleep(5);
		}
	}
#ifdef REPORT_TEXT
	for (int part = 0; part < 3; part++)     /* три репортёра на CPU1..3: каждый несёт свои 8 символов сообщения */
		if (fork() == 0) {
			cpu_set_t cs; CPU_ZERO(&cs); CPU_SET(part + 1, &cs); sched_setaffinity(0, sizeof(cs), &cs);
			sleep(REPORT_AT);
			report_and_hang(part);
		}
#elif !defined(NO_REPORT)
	if (fork() == 0) {                       /* B: отчёт через REPORT_AT секунд */
		sleep(REPORT_AT);
		report_and_hang(0);
	}
#endif
#ifdef ROOTFS_BOOT
	if (fork() == 0) {                       /* кормилец WDT живёт вечно, пока жив процесс (после switch_root тоже) */
		for (;;) {
			if (wfd >= 0 && !android_guard_expired() && write(wfd, "x", 1) < 0) {}
			sleep(5);
		}
	}
	for (int i = 3; i < 256; i++) close(i);   /* fd (в т.ч. /dev/watchdog) не должны утекать в boot.sh и дальше в Android: zygote падает на «Not whitelisted» */
	{
		static char *const argv[] = { "/bin/busybox", "sh", "/etc/boot.sh", NULL };
		execv(argv[0], argv);
		printf("exec boot.sh failed: %s\n", strerror(errno));
	}
#endif
	for (int n = 0; n < HOLD_SECONDS; n++) {
		if (wfd >= 0 && write(wfd, "x", 1) < 0) {}
		printf("t=%3d s stage=%d\n", n, *stage);
		sleep(1);
	}
	printf("stop feeding WDT -> reset in ~31 s expected\n");
	for (;;) sleep(60);
}
