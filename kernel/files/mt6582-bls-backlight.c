// SPDX-License-Identifier: GPL-2.0
/*
 * Подсветка ZH960 (MT6582): ШИМ блока DISP BLS (физ. 0x1400A000), 10-битная скважность, выход — пад GPIO90 (DISP_PWM).
 * Порт disp_bls_set_backlight() из downstream (ddp_bls.c, вариант USE_DISP_BLS_MUTEX).
 *
 * Регистры BLS теневые: новая скважность попадает на ШИМ только при отпускании MM_MUTEX, в модулях которого есть BLS.
 * Мьютекс дисплейного конвейера (MUTEX0, им владеет mt6582-ovl-drm) BLS не содержит, поэтому, как в стоке,
 * заводим отдельный MUTEX3 в одиночном режиме (MOD = BLS, SOF = single). Без него запись PWM_DUTY не действует
 * (проверено замером пада GPIO90: всегда 100 %).
 *
 * DT: compatible = "jlinksz,mt6582-bls-backlight";
 *     reg = <0x1400a000 0x400>, <0x1400e080 0x20>;	(BLS, MM_MUTEX3)
 */
#include <linux/backlight.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>

#define BLS_EN		0x00
#define BLS_PWM_DUTY	0xa0
#define BLS_PWM_EN	BIT(16)
#define DUTY_MAX	1023
/* Минимальная скважность для уровня 1: ниже ~2 % панель практически гаснет, а 0 — это «выключено». */
#define DUTY_MIN	20

/* MM_MUTEX3, смещения относительно 0x1400e080 */
#define MUTEX_EN	0x00
#define MUTEX_LOCK	0x04
#define MUTEX_RST	0x08
#define MUTEX_MOD	0x0c
#define MUTEX_SOF	0x10
#define MUTEX_LOCKED	BIT(1)
#define MOD_BLS		BIT(9)
#define SOF_SINGLE	0

struct bls_bl {
	void __iomem *base;
	void __iomem *mutex;
	struct device *dev;
	struct mutex lock;
};

static int bls_mutex_get(struct bls_bl *b)
{
	u32 v;

	writel(1, b->mutex + MUTEX_LOCK);
	return readl_poll_timeout(b->mutex + MUTEX_LOCK, v, v & MUTEX_LOCKED, 10, 100000);
}

static int bls_mutex_release(struct bls_bl *b)
{
	u32 v;

	writel(0, b->mutex + MUTEX_LOCK);
	return readl_poll_timeout(b->mutex + MUTEX_LOCK, v, !(v & MUTEX_LOCKED), 10, 100000);
}

static int bls_update(struct backlight_device *bd)
{
	struct bls_bl *b = bl_get_data(bd);
	int level = backlight_get_brightness(bd);
	u32 en, duty;
	int ret;

	duty = level ? DUTY_MIN + (level - 1) * (DUTY_MAX - DUTY_MIN) / (bd->props.max_brightness - 1) : 0;

	mutex_lock(&b->lock);
	ret = bls_mutex_get(b);
	if (ret) {
		dev_err_ratelimited(b->dev, "MM_MUTEX3: не захвачен\n");
		goto out;
	}
	writel(duty, b->base + BLS_PWM_DUTY);
	en = readl(b->base + BLS_EN);
	writel(level ? en | BLS_PWM_EN : en & ~BLS_PWM_EN, b->base + BLS_EN);
	ret = bls_mutex_release(b);
	if (ret)
		dev_err_ratelimited(b->dev, "MM_MUTEX3: не отпущен\n");
out:
	mutex_unlock(&b->lock);
	return ret;
}

static const struct backlight_ops bls_ops = {
	.options = BL_CORE_SUSPENDRESUME,
	.update_status = bls_update,
};

static int bls_probe(struct platform_device *pdev)
{
	struct backlight_properties props = {
		.type = BACKLIGHT_RAW,
		.scale = BACKLIGHT_SCALE_LINEAR,	/* скважность ШИМ ~ яркость: Phosh/GNOME строят по ней перцептивную шкалу */
		.max_brightness = 255,
	};
	struct backlight_device *bd;
	struct bls_bl *b;
	u32 duty;

	b = devm_kzalloc(&pdev->dev, sizeof(*b), GFP_KERNEL);
	if (!b)
		return -ENOMEM;
	b->dev = &pdev->dev;
	mutex_init(&b->lock);
	b->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(b->base))
		return PTR_ERR(b->base);
	b->mutex = devm_platform_ioremap_resource(pdev, 1);
	if (IS_ERR(b->mutex))
		return PTR_ERR(b->mutex);

	/* MUTEX3: только BLS, одиночный режим (как disp_bls_config() в стоке) */
	writel(1, b->mutex + MUTEX_RST);
	writel(0, b->mutex + MUTEX_RST);
	writel(MOD_BLS, b->mutex + MUTEX_MOD);
	writel(SOF_SINGLE, b->mutex + MUTEX_SOF);
	writel(1, b->mutex + MUTEX_EN);

	/* стартуем с яркости, выставленной загрузчиком */
	duty = readl(b->base + BLS_PWM_DUTY) & DUTY_MAX;
	props.brightness = duty > DUTY_MIN ? 1 + (duty - DUTY_MIN) * 254 / (DUTY_MAX - DUTY_MIN) : 128;
	props.power = BACKLIGHT_POWER_ON;
	bd = devm_backlight_device_register(&pdev->dev, "lcd-backlight", &pdev->dev, b, &bls_ops, &props);
	if (IS_ERR(bd))
		return PTR_ERR(bd);
	platform_set_drvdata(pdev, bd);
	backlight_update_status(bd);
	dev_info(&pdev->dev, "BLS: PWM_DUTY от загрузчика %u, уровень %d/255\n", duty, props.brightness);
	return 0;
}

static const struct of_device_id bls_of_match[] = { { .compatible = "jlinksz,mt6582-bls-backlight" }, {} };
MODULE_DEVICE_TABLE(of, bls_of_match);

static struct platform_driver bls_driver = {
	.probe = bls_probe,
	.driver = { .name = "mt6582-bls-backlight", .of_match_table = bls_of_match },
};
module_platform_driver(bls_driver);

MODULE_DESCRIPTION("MT6582 DISP BLS PWM backlight (ZH960)");
MODULE_LICENSE("GPL");
