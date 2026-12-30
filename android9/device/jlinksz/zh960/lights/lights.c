/* ZH960: HAL подсветки. Стандартный light@2.0-impl вызывает legacy-модуль lights.<ro.hardware>; он пишет в backlight-класс ядра. */
#define LOG_TAG "lights.zh960"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <log/log.h>
#include <hardware/hardware.h>
#include <hardware/lights.h>

#define BL_DIR "/sys/class/backlight/lcd-backlight"

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static int write_int(const char *path, int v)
{
	char buf[16];
	int fd = open(path, O_WRONLY), n;

	if (fd < 0)
		return -errno;
	n = snprintf(buf, sizeof(buf), "%d", v);
	n = write(fd, buf, n) < 0 ? -errno : 0;
	close(fd);
	return n;
}

static int read_int(const char *path, int def)
{
	char buf[16] = "";
	int fd = open(path, O_RDONLY);

	if (fd < 0)
		return def;
	if (read(fd, buf, sizeof(buf) - 1) > 0)
		def = atoi(buf);
	close(fd);
	return def;
}

static int set_backlight(struct light_device_t *dev, struct light_state_t const *state)
{
	int max, br, r, g, b, v;

	if (!state)
		return -EINVAL;
	r = (state->color >> 16) & 0xff;
	g = (state->color >> 8) & 0xff;
	b = state->color & 0xff;
	br = (77 * r + 150 * g + 29 * b) >> 8;
	max = read_int(BL_DIR "/max_brightness", 255);
	/* нулевую яркость не допускаем (чёрный экран без способа вернуть): минимум — 1 при ненулевом запросе */
	v = br * max / 255;
	if (br > 0 && v < 1)
		v = 1;
	pthread_mutex_lock(&lock);
	r = write_int(BL_DIR "/brightness", v);
	pthread_mutex_unlock(&lock);
	if (r)
		ALOGE("запись яркости %d: %d", v, r);
	return r;
}

static int set_noop(struct light_device_t *dev, struct light_state_t const *state)
{
	return 0;
}

static int close_light(struct hw_device_t *dev)
{
	free(dev);
	return 0;
}

static int open_lights(const struct hw_module_t *module, char const *name, struct hw_device_t **device)
{
	struct light_device_t *dev;
	int (*fn)(struct light_device_t *, struct light_state_t const *);

	if (!strcmp(name, LIGHT_ID_BACKLIGHT))
		fn = set_backlight;
	else if (!strcmp(name, LIGHT_ID_NOTIFICATIONS) || !strcmp(name, LIGHT_ID_BATTERY) ||
		 !strcmp(name, LIGHT_ID_ATTENTION) || !strcmp(name, LIGHT_ID_BUTTONS))
		return -EINVAL;	/* светодиодов нет — HAL сообщит «не поддерживается» */
	else
		return -EINVAL;
	dev = calloc(1, sizeof(*dev));
	if (!dev)
		return -ENOMEM;
	dev->common.tag = HARDWARE_DEVICE_TAG;
	dev->common.version = 0;
	dev->common.module = (struct hw_module_t *)module;
	dev->common.close = close_light;
	dev->set_light = fn;
	*device = &dev->common;
	(void)set_noop;
	return 0;
}

static struct hw_module_methods_t lights_methods = { .open = open_lights };

struct hw_module_t HAL_MODULE_INFO_SYM = {
	.tag = HARDWARE_MODULE_TAG,
	.version_major = 1,
	.version_minor = 0,
	.id = LIGHTS_HARDWARE_MODULE_ID,
	.name = "ZH960 lights",
	.author = "zh960",
	.methods = &lights_methods,
};
