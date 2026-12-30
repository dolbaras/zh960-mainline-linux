/*
 * ZH960: legacy sensors HAL (sensors.zh960.so) — акселерометр da217 (MiraMEMS) через IIO sysfs.
 * Матрица монтажа: сток (direction=6) {1,-1,-1} относительно экрана стока, у которого ro.sf.hwrotation=180;
 * у нас экран без этого поворота, поэтому X и Y ещё раз меняют знак: x' = -x, y' = y, z' = -z.
 * Поправка настраивается без пересборки: persist.zh960.accel.rot = 0|90|180|270 (поворот вокруг оси Z поверх
 * базовой матрицы {1,-1,-1}; по умолчанию 180).
 * Опрос по таймеру (потоковый режим), без прерываний/FIFO.
 */
#define LOG_TAG "sensors.zh960"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <log/log.h>
#include <cutils/properties.h>
#include <hardware/hardware.h>
#include <hardware/sensors.h>

#define HANDLE_ACCEL 0
#define MIN_DELAY_NS 20000000LL

static char iio_dir[128];

static struct sensor_t sensor_list[] = {
	{
		.name = "DA217 Accelerometer",
		.vendor = "MiraMEMS",
		.version = 1,
		.handle = HANDLE_ACCEL,
		.type = SENSOR_TYPE_ACCELEROMETER,
		.maxRange = 19.6133f,
		.resolution = 0.0024f,
		.power = 0.2f,
		.minDelay = 20000,
		.fifoReservedEventCount = 0,
		.fifoMaxEventCount = 0,
		.stringType = SENSOR_STRING_TYPE_ACCELEROMETER,
		.requiredPermission = "",
		.maxDelay = 500000,
		.flags = SENSOR_FLAG_CONTINUOUS_MODE,
		.reserved = {},
	},
};

struct zh960_sensors {
	struct sensors_poll_device_1 dev;
	pthread_mutex_t lock;
	pthread_cond_t cond;
	int active;
	int flush_pending;
	int64_t delay_ns;
	float scale;
};

static int64_t now_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_BOOTTIME, &ts);
	return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int read_int(const char *name, int *val)
{
	char path[192], buf[32];
	int fd, n;

	snprintf(path, sizeof(path), "%s/%s", iio_dir, name);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return -errno;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return -EIO;
	buf[n] = 0;
	*val = atoi(buf);
	return 0;
}

static float read_scale(void)
{
	char path[192], buf[32];
	int fd, n;

	snprintf(path, sizeof(path), "%s/in_accel_scale", iio_dir);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0.0023941f;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return 0.0023941f;
	buf[n] = 0;
	return strtof(buf, NULL);
}

static void find_iio(void)
{
	DIR *d = opendir("/sys/bus/iio/devices");
	struct dirent *e;

	iio_dir[0] = 0;
	if (!d)
		return;
	while ((e = readdir(d))) {
		char path[192], name[32] = {0};
		int fd, n;

		if (strncmp(e->d_name, "iio:device", 10))
			continue;
		snprintf(path, sizeof(path), "/sys/bus/iio/devices/%s/name", e->d_name);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		n = read(fd, name, sizeof(name) - 1);
		close(fd);
		if (n > 0 && !strncmp(name, "da217", 5)) {
			snprintf(iio_dir, sizeof(iio_dir), "/sys/bus/iio/devices/%s", e->d_name);
			break;
		}
	}
	closedir(d);
}

static int s_activate(struct sensors_poll_device_t *dev, int handle, int enabled)
{
	struct zh960_sensors *s = (struct zh960_sensors *)dev;

	if (handle != HANDLE_ACCEL)
		return -EINVAL;
	pthread_mutex_lock(&s->lock);
	s->active = enabled ? 1 : 0;
	pthread_cond_broadcast(&s->cond);
	pthread_mutex_unlock(&s->lock);
	return 0;
}

static int s_setDelay(struct sensors_poll_device_t *dev, int handle, int64_t ns)
{
	struct zh960_sensors *s = (struct zh960_sensors *)dev;

	if (handle != HANDLE_ACCEL)
		return -EINVAL;
	pthread_mutex_lock(&s->lock);
	s->delay_ns = ns < MIN_DELAY_NS ? MIN_DELAY_NS : ns;
	pthread_mutex_unlock(&s->lock);
	return 0;
}

static int s_batch(struct sensors_poll_device_1 *dev, int handle, int flags, int64_t period_ns,
		   int64_t timeout)
{
	return s_setDelay((struct sensors_poll_device_t *)dev, handle, period_ns);
}

static int s_flush(struct sensors_poll_device_1 *dev, int handle)
{
	struct zh960_sensors *s = (struct zh960_sensors *)dev;

	if (handle != HANDLE_ACCEL)
		return -EINVAL;
	pthread_mutex_lock(&s->lock);
	s->flush_pending = 1;
	pthread_cond_broadcast(&s->cond);
	pthread_mutex_unlock(&s->lock);
	return 0;
}

static int s_poll(struct sensors_poll_device_t *dev, sensors_event_t *data, int count)
{
	struct zh960_sensors *s = (struct zh960_sensors *)dev;
	int64_t delay;
	int x, y, z;

	if (count < 1)
		return -EINVAL;
	pthread_mutex_lock(&s->lock);
	while (!s->active && !s->flush_pending)
		pthread_cond_wait(&s->cond, &s->lock);
	if (s->flush_pending) {
		s->flush_pending = 0;
		pthread_mutex_unlock(&s->lock);
		memset(data, 0, sizeof(*data));
		data->version = META_DATA_VERSION;
		data->sensor = 0;
		data->type = SENSOR_TYPE_META_DATA;
		data->meta_data.what = META_DATA_FLUSH_COMPLETE;
		data->meta_data.sensor = HANDLE_ACCEL;
		data->timestamp = 0;
		return 1;
	}
	delay = s->delay_ns;
	pthread_mutex_unlock(&s->lock);

	{
		struct timespec ts = { delay / 1000000000LL, delay % 1000000000LL };
		nanosleep(&ts, NULL);
	}

	if (read_int("in_accel_x_raw", &x) || read_int("in_accel_y_raw", &y) ||
	    read_int("in_accel_z_raw", &z)) {
		x = y = z = 0;
	}
	memset(data, 0, sizeof(*data));
	data->version = sizeof(sensors_event_t);
	data->sensor = HANDLE_ACCEL;
	data->type = SENSOR_TYPE_ACCELEROMETER;
	data->timestamp = now_ns();
	data->acceleration.status = SENSOR_STATUS_ACCURACY_HIGH;
	{
		char v[PROPERTY_VALUE_MAX];
		int bx = x, by = -y, rx, ry;

		property_get("persist.zh960.accel.rot", v, "180");
		switch (atoi(v)) {
		case 90:  rx = -by; ry = bx;  break;
		case 180: rx = -bx; ry = -by; break;
		case 270: rx = by;  ry = -bx; break;
		default:  rx = bx;  ry = by;  break;
		}
		data->acceleration.x = rx * s->scale;
		data->acceleration.y = ry * s->scale;
		data->acceleration.z = -z * s->scale;
	}
	return 1;
}

static int s_close(struct hw_device_t *dev)
{
	struct zh960_sensors *s = (struct zh960_sensors *)dev;

	free(s);
	return 0;
}

static int s_get_sensors_list(struct sensors_module_t *module, struct sensor_t const **list)
{
	*list = sensor_list;
	return (int)(sizeof(sensor_list) / sizeof(sensor_list[0]));
}

static int s_set_operation_mode(unsigned int mode)
{
	return mode ? -EINVAL : 0;
}

static int s_open(const struct hw_module_t *module, const char *id, struct hw_device_t **device)
{
	struct zh960_sensors *s;

	find_iio();
	if (!iio_dir[0]) {
		ALOGE("акселерометр da217 не найден в /sys/bus/iio/devices");
		return -ENODEV;
	}
	s = calloc(1, sizeof(*s));
	if (!s)
		return -ENOMEM;
	pthread_mutex_init(&s->lock, NULL);
	pthread_cond_init(&s->cond, NULL);
	s->delay_ns = 200000000LL;
	s->scale = read_scale();
	s->dev.common.tag = HARDWARE_DEVICE_TAG;
	s->dev.common.version = SENSORS_DEVICE_API_VERSION_1_3;
	s->dev.common.module = (struct hw_module_t *)module;
	s->dev.common.close = s_close;
	s->dev.activate = s_activate;
	s->dev.setDelay = s_setDelay;
	s->dev.poll = s_poll;
	s->dev.batch = s_batch;
	s->dev.flush = s_flush;
	*device = &s->dev.common;
	ALOGI("da217: %s, scale %f", iio_dir, s->scale);
	return 0;
}

static struct hw_module_methods_t sensors_methods = { .open = s_open };

struct sensors_module_t HAL_MODULE_INFO_SYM = {
	.common = {
		.tag = HARDWARE_MODULE_TAG,
		.module_api_version = SENSORS_MODULE_API_VERSION_0_1,
		.hal_api_version = HARDWARE_HAL_API_VERSION,
		.id = SENSORS_HARDWARE_MODULE_ID,
		.name = "ZH960 sensors",
		.author = "zh960",
		.methods = &sensors_methods,
	},
	.get_sensors_list = s_get_sensors_list,
	.set_operation_mode = s_set_operation_mode,
};
