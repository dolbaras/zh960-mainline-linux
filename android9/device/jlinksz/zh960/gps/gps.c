/* GPS HAL ZH960: читает NMEA от службы zh960-gps (127.0.0.1:10110), которая запускает стоковый движок MediaTek,
 * пока есть подключённые клиенты. Подключение = GPS включён, отключение = выключен (через 20 с). */
#define LOG_TAG "gps.zh960"
#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <cutils/log.h>
#include <hardware/gps.h>

#define MAX_USED 64

static GpsCallbacks cb;
static volatile int running;
static int thread_alive;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* накопленное за один цикл вывода (GGA, GSA, GSV, RMC, VTG, ACCURACY) */
static struct {
	GpsLocation loc;
	int fix;
	GnssSvStatus sv;
	int used[MAX_USED], nused;
} st;

static void report_status(GpsStatusValue v)
{
	GpsStatus s = { .size = sizeof(s), .status = v };

	if (cb.status_cb)
		cb.status_cb(&s);
}

static int split(char *s, char **f, int max)
{
	int n = 0;

	while (n < max) {
		f[n++] = s;
		s = strchr(s, ',');
		if (!s)
			break;
		*s++ = 0;
	}
	return n;
}

static double degrees(const char *v, const char *hemi)
{
	double x = atof(v), d = floor(x / 100), r = d + (x - d * 100) / 60;

	return (*hemi == 'S' || *hemi == 'W') ? -r : r;
}

static GpsUtcTime utc_ms(const char *date, const char *tod)
{
	struct tm tm = { 0 };
	double t = atof(tod);
	int hms = (int)t;
	time_t sec;

	if (strlen(date) != 6)
		return (GpsUtcTime)time(NULL) * 1000;
	tm.tm_mday = (date[0] - '0') * 10 + date[1] - '0';
	tm.tm_mon = (date[2] - '0') * 10 + date[3] - '0' - 1;
	tm.tm_year = 100 + (date[4] - '0') * 10 + date[5] - '0';
	tm.tm_hour = hms / 10000;
	tm.tm_min = hms / 100 % 100;
	tm.tm_sec = hms % 100;
	sec = timegm(&tm);
	return (GpsUtcTime)sec * 1000 + (GpsUtcTime)((t - hms) * 1000);
}

static void add_sv(const char *talker, int prn, const char *el, const char *az, const char *snr)
{
	GnssSvInfo *i;

	if (st.sv.num_svs >= GNSS_MAX_SVS || prn <= 0)
		return;
	i = &st.sv.gnss_sv_list[st.sv.num_svs++];
	memset(i, 0, sizeof(*i));
	i->size = sizeof(*i);
	i->constellation = GNSS_CONSTELLATION_GPS;
	i->svid = prn;
	if (!strcmp(talker, "GL")) {
		i->constellation = GNSS_CONSTELLATION_GLONASS;
		if (prn > 64)
			i->svid = prn - 64;
	} else if (!strcmp(talker, "BD") || !strcmp(talker, "GB")) {
		i->constellation = GNSS_CONSTELLATION_BEIDOU;
		if (prn > 200)
			i->svid = prn - 200;
	} else if (!strcmp(talker, "GA")) {
		i->constellation = GNSS_CONSTELLATION_GALILEO;
	} else if (prn >= 33 && prn <= 64) {
		i->constellation = GNSS_CONSTELLATION_SBAS;
		i->svid = prn + 87;
	}
	i->elevation = atof(el);
	i->azimuth = atof(az);
	i->c_n0_dbhz = atof(snr);
	for (int k = 0; k < st.nused; k++)
		if (st.used[k] == prn)
			i->flags |= GNSS_SV_FLAGS_USED_IN_FIX;
}

/* конец цикла: отдать спутники и координаты */
static void flush_cycle(void)
{
	st.sv.size = sizeof(st.sv);
	if (cb.gnss_sv_status_cb)
		cb.gnss_sv_status_cb(&st.sv);
	if (st.fix && cb.location_cb) {
		st.loc.size = sizeof(st.loc);
		cb.location_cb(&st.loc);
	}
	memset(&st, 0, sizeof(st));
}

static void sentence(char *line)
{
	char raw[256], talker[3], *f[32], *star;
	int n, len;

	len = snprintf(raw, sizeof(raw), "%s\r\n", line);
	if (cb.nmea_cb && len < (int)sizeof(raw))
		cb.nmea_cb((GpsUtcTime)time(NULL) * 1000, raw, len);
	star = strchr(line, '*');
	if (star)
		*star = 0;
	n = split(line, f, 32);
	if (strlen(f[0]) < 6)
		return;
	memcpy(talker, f[0] + 1, 2);
	talker[2] = 0;

	if (!strcmp(f[0] + 3, "GGA") && n > 9) {
		if (atoi(f[6]) > 0) {
			st.fix = 1;
			st.loc.latitude = degrees(f[2], f[3]);
			st.loc.longitude = degrees(f[4], f[5]);
			st.loc.altitude = atof(f[9]);
			st.loc.flags |= GPS_LOCATION_HAS_LAT_LONG | GPS_LOCATION_HAS_ALTITUDE;
		}
	} else if (!strcmp(f[0] + 3, "GSA") && n > 14) {
		for (int i = 3; i < 15 && st.nused < MAX_USED; i++)
			if (*f[i])
				st.used[st.nused++] = atoi(f[i]);
	} else if (!strcmp(f[0] + 3, "GSV") && n > 3) {
		for (int i = 4; i + 3 < n; i += 4)
			add_sv(talker, atoi(f[i]), f[i + 1], f[i + 2], f[i + 3]);
	} else if (!strcmp(f[0] + 3, "RMC") && n > 9) {
		st.loc.timestamp = utc_ms(f[9], f[1]);
		if (*f[2] == 'A') {
			st.loc.speed = atof(f[7]) * 0.514444;
			st.loc.flags |= GPS_LOCATION_HAS_SPEED;
			if (*f[8]) {
				st.loc.bearing = atof(f[8]);
				st.loc.flags |= GPS_LOCATION_HAS_BEARING;
			}
		}
	} else if (!strcmp(f[0], "$GPACCURACY") && n > 1) {
		st.loc.accuracy = atof(f[1]);
		st.loc.flags |= GPS_LOCATION_HAS_ACCURACY;
		flush_cycle();
	}
}

static int dial(void)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(10110) };
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);

	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (fd >= 0 && connect(fd, (struct sockaddr *)&a, sizeof(a))) {
		close(fd);
		fd = -1;
	}
	return fd;
}

static void reader(void *unused)
{
	char buf[1024];
	size_t have = 0;
	int fd = -1;

	for (;;) {
		pthread_mutex_lock(&lock);
		if (!running) {
			thread_alive = 0;
			pthread_mutex_unlock(&lock);
			break;
		}
		pthread_mutex_unlock(&lock);
		if (fd < 0) {
			fd = dial();
			have = 0;
			memset(&st, 0, sizeof(st));
			if (fd < 0) {
				sleep(2);
				continue;
			}
		}
		struct pollfd p = { .fd = fd, .events = POLLIN };
		if (poll(&p, 1, 500) <= 0)
			continue;
		ssize_t r = read(fd, buf + have, sizeof(buf) - 1 - have);
		if (r <= 0) {
			close(fd);
			fd = -1;
			sleep(1);
			continue;
		}
		have += r;
		buf[have] = 0;
		char *s = buf, *e;
		while ((e = strchr(s, '\n'))) {
			*e = 0;
			if (e > s && e[-1] == '\r')
				e[-1] = 0;
			if (*s == '$')
				sentence(s);
			s = e + 1;
		}
		have = strlen(s);
		memmove(buf, s, have);
		if (have >= sizeof(buf) - 1)
			have = 0;
	}
	if (fd >= 0)
		close(fd);
}

static int gps_init(GpsCallbacks *callbacks)
{
	GnssSystemInfo info = { .size = sizeof(info), .year_of_hw = 2015 };

	cb = *callbacks;
	if (cb.set_capabilities_cb)
		cb.set_capabilities_cb(GPS_CAPABILITY_SCHEDULING);
	if (cb.set_system_info_cb)
		cb.set_system_info_cb(&info);
	return 0;
}

static int gps_start(void)
{
	pthread_mutex_lock(&lock);
	if (!running) {
		running = 1;
		report_status(GPS_STATUS_ENGINE_ON);
		report_status(GPS_STATUS_SESSION_BEGIN);
		if (!thread_alive) {
			thread_alive = 1;
			cb.create_thread_cb("gps.zh960", reader, NULL);
		}
	}
	pthread_mutex_unlock(&lock);
	return 0;
}

static int gps_stop(void)
{
	pthread_mutex_lock(&lock);
	if (running) {
		running = 0;
		report_status(GPS_STATUS_SESSION_END);
		report_status(GPS_STATUS_ENGINE_OFF);
	}
	pthread_mutex_unlock(&lock);
	return 0;
}

static void gps_cleanup(void) { gps_stop(); }
static int gps_inject_time(GpsUtcTime t, int64_t ref, int unc) { return 0; }
static int gps_inject_location(double lat, double lon, float acc) { return 0; }
static void gps_delete_aiding(GpsAidingData flags) { }
static int gps_set_mode(GpsPositionMode mode, GpsPositionRecurrence rec, uint32_t interval, uint32_t acc, uint32_t time_ms) { return 0; }
static const void *gps_extension(const char *name) { return NULL; }

static const GpsInterface iface = {
	.size = sizeof(GpsInterface),
	.init = gps_init,
	.start = gps_start,
	.stop = gps_stop,
	.cleanup = gps_cleanup,
	.inject_time = gps_inject_time,
	.inject_location = gps_inject_location,
	.delete_aiding_data = gps_delete_aiding,
	.set_position_mode = gps_set_mode,
	.get_extension = gps_extension,
};

static const GpsInterface *get_iface(struct gps_device_t *dev) { return &iface; }

static int dev_close(struct hw_device_t *dev)
{
	free(dev);
	return 0;
}

static int dev_open(const struct hw_module_t *module, const char *name, struct hw_device_t **device)
{
	struct gps_device_t *d = calloc(1, sizeof(*d));

	if (!d)
		return -ENOMEM;
	d->common.tag = HARDWARE_DEVICE_TAG;
	d->common.module = (struct hw_module_t *)module;
	d->common.close = dev_close;
	d->get_gps_interface = get_iface;
	*device = &d->common;
	return 0;
}

static struct hw_module_methods_t methods = { .open = dev_open };

struct hw_module_t HAL_MODULE_INFO_SYM = {
	.tag = HARDWARE_MODULE_TAG,
	.module_api_version = 1,
	.hal_api_version = HARDWARE_HAL_API_VERSION,
	.id = GPS_HARDWARE_MODULE_ID,
	.name = "ZH960 GPS",
	.author = "zh960",
	.methods = &methods,
};
