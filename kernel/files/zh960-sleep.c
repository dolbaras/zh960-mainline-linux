// SPDX-License-Identifier: GPL-2.0
/*
 * ZH960: пробуждение из s2idle и будильник RTC — загружаемым модулем, без изменения образа ядра.
 *
 * Линия INT PMIC MT6323 заведена на EINT 25 SoC -> GIC SPI 113 (через mediatek,mt6577-sysirq), в DT ядра она не описана,
 * поэтому у PMIC «нет прерываний»: кнопки опрашиваются (mt6323-charger), у RTC нет будильника, будить сон нечем.
 * Модуль берёт линию себе и даёт:
 *  - пробуждение кнопкой питания и подключением зарядки (кнопки по-прежнему читает опрос mt6323-charger);
 *  - второй RTC «zh960-alarm» с будильником (те же регистры MT6323): им пользуются alarmtimer (будильники Android) и rtcwake;
 *  - без сна на зарядке: во сне предел заряда и температуру батареи некому проверять. Пока зарядник подключён, модуль
 *    держит источник пробуждения (Android ждёт его освобождения, а не повторяет попытки) и отклоняет прямое засыпание
 *    (echo freeze, elogind); allow_on_charger=1 — снять.
 * Выгрузка (rmmod zh960-sleep) возвращает всё как было.
 */
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irqdomain.h>
#include <linux/mfd/mt6397/core.h>
#include <linux/mfd/mt6397/rtc.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeirq.h>
#include <linux/pm_wakeup.h>
#include <linux/regmap.h>
#include <linux/rtc.h>
#include <linux/suspend.h>
#include <linux/workqueue.h>

#define EINT_BASE	0x1000b000
#define EINT_PMIC	BIT(25)		/* канал 25 — в первом 32-битном слове каждого банка регистров */
#define EINT_STA	0x000
#define EINT_INTACK	0x040
#define EINT_MASK_SET	0x0c0
#define EINT_MASK_CLR	0x100
#define EINT_SENS_SET	0x180
#define EINT_POL_SET	0x340
#define EINT_D0_EN	0x400

#define PMIC_CHR_CON0		0x0000
#define PMIC_CHRDET		BIT(5)
#define PMIC_CHRSTATUS		0x0142	/* бит1: PWRKEY (0 = нажата) */
#define PMIC_INT_CON0		0x0160
#define PMIC_INT_CON0_SET	0x0162
#define PMIC_INT_CON0_CLR	0x0164
#define PMIC_INT_CON1		0x0166
#define PMIC_INT_CON1_SET	0x0168
#define PMIC_INT_CON1_CLR	0x016a
#define PMIC_INT_STATUS0	0x0172
#define PMIC_INT_STATUS1	0x0174
#define PMIC_INT_PWRKEY		BIT(5)	/* STATUS0 */
#define PMIC_INT_CHRDET		BIT(10)	/* STATUS0 */
#define PMIC_INT_RTC		BIT(4)	/* STATUS1: прерывание 20 */

#define RTC_BASE		0x8000
#define RTC_YEAR_BASE		68	/* год в регистрах — от 1968 (mediatek,year-base-1968) */
#define CHARGER_POLL_S		3

static bool allow_on_charger;
module_param(allow_on_charger, bool, 0644);
MODULE_PARM_DESC(allow_on_charger, "разрешить сон при подключённой зарядке");

static unsigned int wake_count;
module_param(wake_count, uint, 0444);
static unsigned int irq_count;
module_param(irq_count, uint, 0444);

struct zh960_sleep {
	struct device *dev;
	struct regmap *rm;
	void __iomem *eint;
	int irq;
	struct input_dev *input;
	struct rtc_device *rtc;
	struct mutex rtc_lock;
	struct notifier_block pm_nb;
	unsigned int con0_orig, con1_orig;
	bool suspended;		/* идёт цикл сна: от prepare до post */
	bool woke_by_key;
	unsigned long burst_t;
	unsigned int burst;
	struct wakeup_source *ws;	/* удерживается, пока подключена зарядка */
	struct delayed_work charger_work;
};

static bool charger_present(struct zh960_sleep *z)
{
	unsigned int v = 0;

	return !regmap_read(z->rm, PMIC_CHR_CON0, &v) && (v & PMIC_CHRDET);
}

static void charger_update(struct zh960_sleep *z)
{
	if (charger_present(z) && !allow_on_charger)
		__pm_stay_awake(z->ws);
	else
		__pm_relax(z->ws);
}

static void charger_work(struct work_struct *w)
{
	struct zh960_sleep *z = container_of(w, struct zh960_sleep, charger_work.work);

	charger_update(z);
	schedule_delayed_work(&z->charger_work, CHARGER_POLL_S * HZ);
}

/* ---------- будильник RTC ---------- */

static int rtc_commit(struct zh960_sleep *z)
{
	u32 v;
	int ret = regmap_write(z->rm, RTC_BASE + RTC_WRTGR_MT6323, 1);

	if (ret)
		return ret;
	return regmap_read_poll_timeout(z->rm, RTC_BASE + RTC_BBPU, v, !(v & RTC_BBPU_CBUSY), 10, 1000000);
}

static int zrtc_read_time(struct device *dev, struct rtc_time *tm)
{
	struct zh960_sleep *z = dev_get_drvdata(dev);
	u16 d[RTC_OFFSET_COUNT];
	u32 sec;
	int ret;

	mutex_lock(&z->rtc_lock);
	do {
		ret = regmap_bulk_read(z->rm, RTC_BASE + RTC_TC_SEC, d, RTC_OFFSET_COUNT);
		if (!ret)
			ret = regmap_read(z->rm, RTC_BASE + RTC_TC_SEC, &sec);
	} while (!ret && sec < d[RTC_OFFSET_SEC]);
	mutex_unlock(&z->rtc_lock);
	if (ret)
		return ret;
	tm->tm_sec = d[RTC_OFFSET_SEC];
	tm->tm_min = d[RTC_OFFSET_MIN];
	tm->tm_hour = d[RTC_OFFSET_HOUR];
	tm->tm_mday = d[RTC_OFFSET_DOM];
	tm->tm_wday = d[RTC_OFFSET_DOW] - 1;
	tm->tm_mon = (d[RTC_OFFSET_MTH] & RTC_TC_MTH_MASK) - 1;
	tm->tm_year = d[RTC_OFFSET_YEAR] + RTC_YEAR_BASE;
	return 0;
}

static int zrtc_read_alarm(struct device *dev, struct rtc_wkalrm *alm)
{
	struct zh960_sleep *z = dev_get_drvdata(dev);
	struct rtc_time *tm = &alm->time;
	u16 d[RTC_OFFSET_COUNT];
	u32 irqen;
	int ret;

	mutex_lock(&z->rtc_lock);
	ret = regmap_read(z->rm, RTC_BASE + RTC_IRQ_EN, &irqen);
	if (!ret)
		ret = regmap_bulk_read(z->rm, RTC_BASE + RTC_AL_SEC, d, RTC_OFFSET_COUNT);
	mutex_unlock(&z->rtc_lock);
	if (ret)
		return ret;
	alm->enabled = !!(irqen & RTC_IRQ_EN_AL);
	tm->tm_sec = d[RTC_OFFSET_SEC] & RTC_AL_SEC_MASK;
	tm->tm_min = d[RTC_OFFSET_MIN] & RTC_AL_MIN_MASK;
	tm->tm_hour = d[RTC_OFFSET_HOUR] & RTC_AL_HOU_MASK;
	tm->tm_mday = d[RTC_OFFSET_DOM] & RTC_AL_DOM_MASK;
	tm->tm_mon = (d[RTC_OFFSET_MTH] & RTC_AL_MTH_MASK) - 1;
	tm->tm_year = (d[RTC_OFFSET_YEAR] & RTC_AL_YEA_MASK) + RTC_YEAR_BASE;
	return 0;
}

/* старшие байты регистров будильника — запасная память прошивки, их сохраняем */
static int zrtc_alarm_enable_locked(struct zh960_sleep *z, bool on)
{
	int ret = regmap_update_bits(z->rm, RTC_BASE + RTC_IRQ_EN, RTC_IRQ_EN_ONESHOT_AL,
				     on ? RTC_IRQ_EN_ONESHOT_AL : 0);

	return ret ? ret : rtc_commit(z);
}

static int zrtc_set_alarm(struct device *dev, struct rtc_wkalrm *alm)
{
	struct zh960_sleep *z = dev_get_drvdata(dev);
	struct rtc_time *tm = &alm->time;
	u16 d[RTC_OFFSET_COUNT];
	int ret;

	mutex_lock(&z->rtc_lock);
	ret = regmap_bulk_read(z->rm, RTC_BASE + RTC_AL_SEC, d, RTC_OFFSET_COUNT);
	if (ret)
		goto out;
#define PUT(i, mask, v) (d[i] = (d[i] & ~(mask)) | ((v) & (mask)))
	PUT(RTC_OFFSET_SEC, RTC_AL_SEC_MASK, tm->tm_sec);
	PUT(RTC_OFFSET_MIN, RTC_AL_MIN_MASK, tm->tm_min);
	PUT(RTC_OFFSET_HOUR, RTC_AL_HOU_MASK, tm->tm_hour);
	PUT(RTC_OFFSET_DOM, RTC_AL_DOM_MASK, tm->tm_mday);
	PUT(RTC_OFFSET_MTH, RTC_AL_MTH_MASK, tm->tm_mon + 1);
	PUT(RTC_OFFSET_YEAR, RTC_AL_YEA_MASK, tm->tm_year - RTC_YEAR_BASE);
#undef PUT
	if (alm->enabled) {
		ret = regmap_bulk_write(z->rm, RTC_BASE + RTC_AL_SEC, d, RTC_OFFSET_COUNT);
		if (!ret)
			ret = regmap_write(z->rm, RTC_BASE + RTC_AL_MASK, RTC_AL_MASK_DOW);
		if (ret)
			goto out;
	}
	ret = zrtc_alarm_enable_locked(z, alm->enabled);
out:
	mutex_unlock(&z->rtc_lock);
	return ret;
}

static int zrtc_alarm_irq_enable(struct device *dev, unsigned int enabled)
{
	struct zh960_sleep *z = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&z->rtc_lock);
	ret = zrtc_alarm_enable_locked(z, enabled);
	mutex_unlock(&z->rtc_lock);
	return ret;
}

static const struct rtc_class_ops zrtc_ops = {
	.read_time = zrtc_read_time,
	.read_alarm = zrtc_read_alarm,
	.set_alarm = zrtc_set_alarm,
	.alarm_irq_enable = zrtc_alarm_irq_enable,
};

/* ---------- прерывание PMIC ---------- */

static irqreturn_t pmic_hardirq(int irq, void *d)
{
	struct zh960_sleep *z = d;

	if (!(readl(z->eint + EINT_STA) & EINT_PMIC))
		return IRQ_NONE;
	writel(EINT_PMIC, z->eint + EINT_MASK_SET);	/* уровень держится, пока не сброшен статус в PMIC */
	writel(EINT_PMIC, z->eint + EINT_INTACK);
	return IRQ_WAKE_THREAD;
}

static irqreturn_t pmic_thread(int irq, void *d)
{
	struct zh960_sleep *z = d;
	unsigned int s0 = 0, s1 = 0, sta = 0;

	regmap_read(z->rm, PMIC_INT_STATUS0, &s0);
	regmap_read(z->rm, PMIC_INT_STATUS1, &s1);
	irq_count++;
	/* зарядка: источник нужен только чтобы разбудить; пока зарядник подключён, статус может не сбрасываться */
	if (s0 & PMIC_INT_CHRDET) {
		regmap_write(z->rm, PMIC_INT_CON0_CLR, PMIC_INT_CHRDET);
		charger_update(z);	/* сразу, пока Android не успел снова уснуть */
	}
	if (s1 & PMIC_INT_RTC) {
		mutex_lock(&z->rtc_lock);
		regmap_read(z->rm, RTC_BASE + RTC_IRQ_STA, &sta);	/* чтение сбрасывает */
		mutex_unlock(&z->rtc_lock);
		if (sta & RTC_IRQ_STA_AL)
			rtc_update_irq(z->rtc, 1, RTC_IRQF | RTC_AF);
	}
	if (s0)
		regmap_write(z->rm, PMIC_INT_STATUS0, s0);	/* W1C */
	if (s1)
		regmap_write(z->rm, PMIC_INT_STATUS1, s1);
	if (z->suspended && (s0 & PMIC_INT_PWRKEY))
		z->woke_by_key = true;
	if (z->suspended)
		pm_wakeup_event(z->dev, 2000);	/* дать пользовательскому пространству время обработать событие */

	if (time_after(jiffies, z->burst_t + HZ)) {
		z->burst_t = jiffies;
		z->burst = 0;
	}
	if (++z->burst > 50) {	/* линия не отпускается — оставляем замаскированной, система работает как без модуля */
		dev_err(z->dev, "шторм прерываний PMIC (STATUS0=%04x STATUS1=%04x), линия отключена\n", s0, s1);
		return IRQ_HANDLED;
	}
	writel(EINT_PMIC, z->eint + EINT_MASK_CLR);
	return IRQ_HANDLED;
}

/* ---------- сон ---------- */

static int zh960_pm_notify(struct notifier_block *nb, unsigned long action, void *data)
{
	struct zh960_sleep *z = container_of(nb, struct zh960_sleep, pm_nb);
	unsigned int v = 0;

	switch (action) {
	case PM_SUSPEND_PREPARE:
		/* прямая запись в /sys/power/state (elogind, меню Phosh) источники пробуждения не проверяет */
		if (!allow_on_charger && charger_present(z)) {
			dev_info_ratelimited(z->dev, "сон отклонён: подключена зарядка\n");
			return NOTIFY_BAD;
		}
		z->woke_by_key = false;
		z->suspended = true;
		break;
	case PM_POST_SUSPEND:
		synchronize_irq(z->irq);
		z->suspended = false;
		mod_delayed_work(system_percpu_wq, &z->charger_work, 0);
		if (z->woke_by_key) {
			wake_count++;
			/*
			 * Кнопку ещё держат — нажатие увидит опрос mt6323-charger (KEY_POWER). Уже отпустили — нажатие
			 * потеряно для опроса, и Android без события пробуждения снова уснёт: сообщаем KEY_WAKEUP.
			 */
			if (!regmap_read(z->rm, PMIC_CHRSTATUS, &v) && (v & BIT(1))) {
				input_report_key(z->input, KEY_WAKEUP, 1);
				input_sync(z->input);
				input_report_key(z->input, KEY_WAKEUP, 0);
				input_sync(z->input);
			}
		}
		break;
	}
	return NOTIFY_OK;
}

static int zh960_suspend(struct device *dev)
{
	struct zh960_sleep *z = dev_get_drvdata(dev);
	unsigned int v = 0;

	/* подключение зарядки должно будить: иначе во сне батарея не заряжается */
	regmap_read(z->rm, PMIC_CHR_CON0, &v);
	if (!(v & PMIC_CHRDET))
		regmap_write(z->rm, PMIC_INT_CON0_SET, PMIC_INT_CHRDET);
	return enable_irq_wake(z->irq);
}

static int zh960_resume(struct device *dev)
{
	struct zh960_sleep *z = dev_get_drvdata(dev);

	regmap_write(z->rm, PMIC_INT_CON0_CLR, PMIC_INT_CHRDET);
	disable_irq_wake(z->irq);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(zh960_pm_ops, zh960_suspend, zh960_resume);

/* ---------- загрузка ---------- */

static int zh960_sleep_probe(struct platform_device *pdev)
{
	struct of_phandle_args a = { .args_count = 3, .args = { 0 /* GIC_SPI */, 113, IRQ_TYPE_LEVEL_HIGH } };
	struct device *dev = &pdev->dev;
	struct platform_device *chg;
	struct mt6397_chip *chip;
	struct device_node *np;
	struct zh960_sleep *z;
	unsigned int s;
	int ret;

	z = devm_kzalloc(dev, sizeof(*z), GFP_KERNEL);
	if (!z)
		return -ENOMEM;
	z->dev = dev;
	mutex_init(&z->rtc_lock);
	platform_set_drvdata(pdev, z);

	/* regmap PMIC — у родителя любого устройства MFD */
	np = of_find_compatible_node(NULL, NULL, "jlinksz,mt6323-charger");
	chg = np ? of_find_device_by_node(np) : NULL;
	of_node_put(np);
	if (!chg)
		return -ENODEV;
	chip = chg->dev.parent ? dev_get_drvdata(chg->dev.parent) : NULL;
	put_device(&chg->dev);
	if (!chip || !chip->regmap)
		return -ENODEV;
	z->rm = chip->regmap;

	z->eint = devm_ioremap(dev, EINT_BASE, 0x1000);
	if (!z->eint)
		return -ENOMEM;
	a.np = of_find_compatible_node(NULL, NULL, "mediatek,mt6577-sysirq");
	if (!a.np)
		return -ENODEV;
	z->irq = irq_create_of_mapping(&a);
	of_node_put(a.np);
	if (!z->irq)
		return -ENXIO;

	z->input = devm_input_allocate_device(dev);
	if (!z->input)
		return -ENOMEM;
	z->input->name = "zh960-wake";
	z->input->id.bustype = BUS_HOST;
	input_set_capability(z->input, EV_KEY, KEY_WAKEUP);
	ret = input_register_device(z->input);
	if (ret)
		return ret;

	/* alarmtimer берёт RTC, у родителя которого разрешено пробуждение: включаем до регистрации RTC */
	device_init_wakeup(dev, true);
	z->rtc = devm_rtc_allocate_device(dev);
	if (IS_ERR(z->rtc))
		return PTR_ERR(z->rtc);
	z->rtc->ops = &zrtc_ops;
	z->rtc->range_min = mktime64(1968, 1, 1, 0, 0, 0);
	z->rtc->range_max = mktime64(2095, 12, 31, 23, 59, 59);

	/*
	 * Источники PMIC: только кнопка питания и RTC. Загрузчик оставляет включёнными и другие (INT_CON0 = 0x0f30),
	 * среди них BVALID_DET — его статус держится, пока подключён USB, и линия INT не отпускается.
	 */
	regmap_read(z->rm, PMIC_INT_CON0, &z->con0_orig);
	regmap_read(z->rm, PMIC_INT_CON1, &z->con1_orig);
	regmap_write(z->rm, PMIC_INT_CON0_CLR, 0xffff & ~PMIC_INT_PWRKEY);
	regmap_write(z->rm, PMIC_INT_CON1_CLR, 0xffff & ~PMIC_INT_RTC);
	regmap_write(z->rm, PMIC_INT_CON0_SET, PMIC_INT_PWRKEY);
	regmap_write(z->rm, PMIC_INT_CON1_SET, PMIC_INT_RTC);
	regmap_read(z->rm, RTC_BASE + RTC_IRQ_STA, &s);
	if (!regmap_read(z->rm, PMIC_INT_STATUS0, &s) && s)
		regmap_write(z->rm, PMIC_INT_STATUS0, s);
	if (!regmap_read(z->rm, PMIC_INT_STATUS1, &s) && s)
		regmap_write(z->rm, PMIC_INT_STATUS1, s);

	writel(EINT_PMIC, z->eint + EINT_MASK_SET);
	writel(EINT_PMIC, z->eint + EINT_SENS_SET);	/* уровень */
	writel(EINT_PMIC, z->eint + EINT_POL_SET);	/* активный высокий */
	writel(readl(z->eint + EINT_D0_EN) | EINT_PMIC, z->eint + EINT_D0_EN);	/* канал — домену AP */
	ret = devm_request_threaded_irq(dev, z->irq, pmic_hardirq, pmic_thread, 0, "zh960-sleep", z);
	if (ret) {
		dev_err(dev, "прерывание PMIC занято (mt6323_charger.key_irq=1?): %d\n", ret);
		goto restore;
	}
	writel(EINT_PMIC, z->eint + EINT_INTACK);
	writel(EINT_PMIC, z->eint + EINT_MASK_CLR);

	ret = devm_rtc_register_device(z->rtc);
	if (ret)
		goto mask;
	z->pm_nb.notifier_call = zh960_pm_notify;
	ret = register_pm_notifier(&z->pm_nb);
	if (ret)
		goto mask;
	z->ws = wakeup_source_register(dev, "zh960-charger");
	if (!z->ws) {
		ret = -ENOMEM;
		unregister_pm_notifier(&z->pm_nb);
		goto mask;
	}
	INIT_DELAYED_WORK(&z->charger_work, charger_work);
	schedule_delayed_work(&z->charger_work, 0);
	dev_info(dev, "пробуждение: прерывание PMIC %d, будильник %s\n", z->irq, dev_name(&z->rtc->dev));
	return 0;

mask:
	writel(EINT_PMIC, z->eint + EINT_MASK_SET);
restore:
	regmap_write(z->rm, PMIC_INT_CON0_CLR, 0xffff);
	regmap_write(z->rm, PMIC_INT_CON1_CLR, 0xffff);
	regmap_write(z->rm, PMIC_INT_CON0_SET, z->con0_orig);
	regmap_write(z->rm, PMIC_INT_CON1_SET, z->con1_orig);
	device_init_wakeup(dev, false);
	return ret;
}

static void zh960_sleep_remove(struct platform_device *pdev)
{
	struct zh960_sleep *z = platform_get_drvdata(pdev);

	unregister_pm_notifier(&z->pm_nb);
	writel(EINT_PMIC, z->eint + EINT_MASK_SET);
	synchronize_irq(z->irq);
	cancel_delayed_work_sync(&z->charger_work);
	wakeup_source_unregister(z->ws);
	regmap_write(z->rm, PMIC_INT_CON0_CLR, 0xffff);
	regmap_write(z->rm, PMIC_INT_CON1_CLR, 0xffff);
	regmap_write(z->rm, PMIC_INT_CON0_SET, z->con0_orig);
	regmap_write(z->rm, PMIC_INT_CON1_SET, z->con1_orig);
	device_init_wakeup(&pdev->dev, false);
}

static struct platform_driver zh960_sleep_drv = {
	.probe = zh960_sleep_probe,
	.remove = zh960_sleep_remove,
	.driver = { .name = "zh960-sleep", .pm = pm_sleep_ptr(&zh960_pm_ops) },
};

static struct platform_device *zh960_sleep_dev;

static int __init zh960_sleep_init(void)
{
	int ret = platform_driver_register(&zh960_sleep_drv);

	if (ret)
		return ret;
	zh960_sleep_dev = platform_device_register_simple("zh960-sleep", PLATFORM_DEVID_NONE, NULL, 0);
	if (IS_ERR(zh960_sleep_dev)) {
		platform_driver_unregister(&zh960_sleep_drv);
		return PTR_ERR(zh960_sleep_dev);
	}
	return 0;
}

static void __exit zh960_sleep_exit(void)
{
	platform_device_unregister(zh960_sleep_dev);
	platform_driver_unregister(&zh960_sleep_drv);
}

module_init(zh960_sleep_init);
module_exit(zh960_sleep_exit);
MODULE_DESCRIPTION("ZH960 wake-up from suspend: PMIC interrupt and RTC alarm");
MODULE_LICENSE("GPL");
