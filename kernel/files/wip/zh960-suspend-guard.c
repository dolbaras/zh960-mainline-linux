// SPDX-License-Identifier: GPL-2.0
/*
 * Сторож для испытаний сна: если планшет не проснулся, он перезагрузится сам.
 *  - от начала засыпания до конца пробуждения тикает hrtimer (limit секунд) -> emergency_restart()
 *    (ловит зависание драйвера в suspend/resume, пока время идёт);
 *  - в самой фазе s2idle время стоит, а mtk_wdt уже остановил аппаратный сторож — поэтому на этапе noirq включаем его
 *    снова прямыми регистрами (31 с). После пробуждения mtk_wdt_resume берёт его обратно.
 * Только для испытаний: сон дольше 31 с под этим модулем закончится сбросом.
 */
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/reboot.h>
#include <linux/suspend.h>

#define WDT_BASE	0x10007000
#define WDT_MODE	0x00
#define WDT_LENGTH	0x04
#define WDT_RST		0x08
#define WDT_MODE_EN	BIT(0)
#define WDT_MODE_EXRST	BIT(2)
#define WDT_MODE_IRQ	BIT(3)
#define WDT_MODE_DUAL	BIT(6)
#define WDT_MODE_KEY	0x22000000

static unsigned int limit = 90;
module_param(limit, uint, 0644);

static void __iomem *wdt;
static struct hrtimer deadman;
static struct platform_device *pdev;

static enum hrtimer_restart deadman_fire(struct hrtimer *t)
{
	pr_emerg("zh960-guard: не проснулись за %u с — перезагрузка\n", limit);
	emergency_restart();
	return HRTIMER_NORESTART;
}

static int guard_notify(struct notifier_block *nb, unsigned long action, void *data)
{
	if (action == PM_SUSPEND_PREPARE)
		hrtimer_start(&deadman, ktime_set(limit, 0), HRTIMER_MODE_REL);
	else if (action == PM_POST_SUSPEND)
		hrtimer_cancel(&deadman);
	return NOTIFY_OK;
}

static struct notifier_block guard_nb = { .notifier_call = guard_notify };

static int guard_noirq(struct device *dev)
{
	u32 m = readl(wdt + WDT_MODE);

	writel((31 * 64) << 5 | 0x8, wdt + WDT_LENGTH);
	writel(0x1971, wdt + WDT_RST);
	m = (m | WDT_MODE_EXRST | WDT_MODE_EN) & ~(WDT_MODE_IRQ | WDT_MODE_DUAL);
	writel((m & 0x00ffffff) | WDT_MODE_KEY, wdt + WDT_MODE);
	return 0;
}

static const struct dev_pm_ops guard_pm = { .suspend_noirq = guard_noirq };
static struct platform_driver guard_drv = { .driver = { .name = "zh960-guard", .pm = &guard_pm } };

static int __init guard_init(void)
{
	wdt = ioremap(WDT_BASE, 0x100);
	if (!wdt)
		return -ENOMEM;
	hrtimer_setup(&deadman, deadman_fire, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	platform_driver_register(&guard_drv);
	pdev = platform_device_register_simple("zh960-guard", PLATFORM_DEVID_NONE, NULL, 0);
	register_pm_notifier(&guard_nb);
	return 0;
}

static void __exit guard_exit(void)
{
	unregister_pm_notifier(&guard_nb);
	platform_device_unregister(pdev);
	platform_driver_unregister(&guard_drv);
	hrtimer_cancel(&deadman);
	iounmap(wdt);
}

module_init(guard_init);
module_exit(guard_exit);
MODULE_DESCRIPTION("ZH960 suspend test guard");
MODULE_LICENSE("GPL");
