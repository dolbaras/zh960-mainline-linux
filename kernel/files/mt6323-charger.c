// SPDX-License-Identifier: GPL-2.0
/*
 * Зарядка и измерение батареи через PMIC MT6323 (ZH960 / MT6582). Порт логики downstream:
 *  charging_hw_pmic.c, battery_meter_hal.c, pmic_mt6323.c (AUXADC), параметры из cust_charging.h:
 *  CV 4.2 В, перезаряд при 4.11 В, окончание заряда при токе < 150 мА, ток USB/AC по умолчанию 450 мА (изменяем).
 * Номера регистров MT6323: CHR_CONn = 0x0000 + 2*n, AUXADC_ADC0..3 = 0x0714.., AUXADC_CON11 = 0x0758, AUXADC_CON22 = 0x076E.
 * Сторожевой таймер зарядки (4 с) обновляется каждые 2 с.
 * Определение типа зарядного устройства (BC1.1) не реализовано: ток ограничен до значения, безопасного для USB-порта.
 *
 * Ограничение заряда для работы 24/7 (sysfs power_supply `battery`):
 *  charge_control_end_threshold (%)  — до какого уровня держать батарею: задаётся напряжение CV зарядника (коды из
 *      стока); линейный зарядник без power-path при CV ниже напряжения батареи сам берёт нагрузку на себя («в плаву»),
 *      батарея не цикляет и не стоит на 4,2 В. Параметр модуля charge_limit задаёт значение при старте.
 *  charge_behaviour = inhibit-charge — полностью выключить зарядник (система работает от батареи; для замеров разряда).
 *      Если напряжение батареи упало ниже INHIBIT_MIN_MV, режим сам возвращается в auto.
 */
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/of_irq.h>
#include <linux/kernel.h>
#include <linux/mfd/mt6397/core.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/workqueue.h>

#define CHR_CON(n)		(2 * (n))
#define CHR_CON0		CHR_CON(0)	/* VCDT_HV_EN[0] CSDAC_EN[3] CHR_EN[4] RGS_CHRDET[5] */
#define CHR_CON1		CHR_CON(1)	/* VCDT_HV_VTH[7:4] */
#define CHR_CON2		CHR_CON(2)	/* VBAT_CV_EN[1] CS_EN[3] */
#define CHR_CON3		CHR_CON(3)	/* VBAT_CV_VTH[4:0] */
#define CHR_CON4		CHR_CON(4)	/* CS_VTH[3:0] */
#define CHR_CON6		CHR_CON(6)	/* VBAT_OV_EN[0] VBAT_OV_VTH[3:1] */
#define CHR_CON7		CHR_CON(7)	/* BATON_EN[0] BATON_HT_EN[1] RGS_BATON_UNDET[12] */
#define CHR_CON13		CHR_CON(13)	/* CHRWDT_TD[3:0] CHRWDT_EN[4] CHRWDT_WR[8] */
#define CHR_CON15		CHR_CON(15)	/* CHRWDT_INT_EN[0] CHRWDT_FLAG_WR[1] */
#define CHR_CON16		CHR_CON(16)	/* USBDL_RST[2] USBDL_SET[3] */
#define CHR_CON18		CHR_CON(18)	/* BC11_BB_CTRL[0] BC11_RST[1] */
#define CHR_CON20		CHR_CON(20)	/* CSDAC_STP_INC[2:0] CSDAC_STP_DEC[6:4] */
#define CHR_CON21		CHR_CON(21)	/* CSDAC_DLY[2:0] CSDAC_STP[6:4] */
#define CHR_CON22		CHR_CON(22)	/* LOW_ICH_DB[5:0] */
#define CHR_CON23		CHR_CON(23)	/* VCDT_MODE[1] CSDAC_MODE[2] HWCV_EN[6] ULC_DET_EN[7] */

#define AUXADC_ADC(n)		(0x0714 + 2 * (n))	/* 0 BATSNS(ch7) 1 ISENSE(ch6) 2 VCDT(ch4) 3 BATON1(ch5) */
#define AUXADC_CON11		0x0758
#define AUXADC_CON22		0x076E
#define ADC_RDY			BIT(15)
#define ADC_OUT			GENMASK(14, 0)

#define CHRDET			BIT(5)
#define BATON_UNDET		BIT(12)

/* значения CS_VTH (индекс = код регистра), мА */
static const int cs_table[16] = { 1600, 1500, 1400, 1300, 1200, 1100, 1000, 900, 800, 700, 650, 550, 450, 300, 200, 70 };

#define VBAT_RECHARGE_MV	4110
#define FULL_CURRENT_MA		150
#define FULL_VBAT_MV		4150
#define R_SENSE_MOHM		200	/* сток cust_battery_meter.h: CUST_R_SENSE 200 без внешнего зарядника; с 68 ток завышался в ~3 раза */
#define BATT_DESIGN_UAH		3500000
#define INHIBIT_MIN_MV		3600	/* ниже — inhibit-charge отменяется (защита от глубокого разряда) */
#define CAP_MARGIN_MV		60	/* у предела CV: батарея не заряжается, зарядник лишь держит напряжение */

/*
 * Порог заряда (%) -> напряжение CV (мВ) и код CHR_CON3[4:0]. Коды — из стокового charging_hw_pmic.c (VBAT_CV_VTH[]),
 * только те, что сток реально записывает. Код 15 = 2,2 В — НИКОГДА не использовать.
 */
static const struct { int pct, mv, code; } cv_map[] = {
	{ 100, 4200, 0 }, { 95, 4150, 28 }, { 90, 4100, 17 }, { 85, 4050, 16 },
	{ 80, 4000, 23 }, { 70, 3900, 22 }, { 60, 3850, 21 }, { 0, 3800, 20 },
};
static int charge_limit = 100;
module_param(charge_limit, int, 0444);
MODULE_PARM_DESC(charge_limit, "начальный порог заряда, % (60..100); можно менять в sysfs");

#define CHRSTATUS	0x0142		/* бит1: PWRKEY (0 = нажата), бит2: HOMEKEY (0 = нажата) */
#define KEY_POLL_MS	40

/*
 * Кнопки по прерыванию (вместо опроса каждые 40 мс = 25 пробуждений CPU в секунду; нужно и для пробуждения из сна).
 * Линия INT PMIC MT6323 -> EINT 25 SoC (сток: CUST_EINT_MT6323_PMIC_NUM 25, уровень, высокий) -> GIC SPI 113 через sysirq.
 * Путь EINT -> GIC проверен 2026-12-09 программным запуском (kernel/files/wip/zh960-eint-test.c). Нажатия — пока не
 * проверены, поэтому режим включается параметром: mt6323_charger.key_irq=1 (командная строка) или на лету
 * echo 1 > /sys/module/mt6323_charger/parameters/key_irq. Шторм (> 50 прерываний/с) -> возврат к опросу.
 */
#define EINT_BASE	0x1000b000
#define EINT_PMIC	BIT(25)		/* регистры канала 25 — первое 32-битное слово */
#define EINT_STA	0x000
#define EINT_INTACK	0x040
#define EINT_MASK_SET	0x0c0
#define EINT_MASK_CLR	0x100
#define EINT_SENS_SET	0x180
#define EINT_POL_SET	0x340
#define EINT_D0_EN	0x400
#define PMIC_INT_CON0_SET	0x0162
#define PMIC_INT_CON0_CLR	0x0164
#define PMIC_INT_CON1_SET	0x0168
#define PMIC_INT_CON1_CLR	0x016a
#define PMIC_INT_CON0		0x0160
#define PMIC_INT_CON1		0x0166
#define PMIC_INT_STATUS0	0x0172
#define PMIC_INT_STATUS1	0x0174
#define PMIC_INT_PWRKEY		BIT(5)	/* STATUS0/CON0 */
#define PMIC_INT_FCHRKEY	BIT(1)	/* STATUS1/CON1: HOMEKEY (на ZH960 — VOL+) */

struct mt6323_chg {
	struct device *dev;
	struct regmap *rm;
	struct power_supply *batt, *mains;
	struct delayed_work work;
	struct delayed_work key_work;
	struct input_dev *keys;
	bool pwr_down, home_down;
	struct mutex lock;
	bool charging;
	bool full;
	bool capped;		/* заряд идёт на пределе CV: батарея не принимает ток, зарядник питает нагрузку */
	bool inhibit;		/* charge_behaviour = inhibit-charge */
	int end_thr, cv_mv, cv_code;
	int cs_idx;
	int cv_polls;	/* сколько подряд опросов Vbat у порога CV: запасное условие окончания заряда */
	int vbat_mv, ichg_ma, vchr_mv;
	int baton_mv;		/* напряжение на термисторе батареи (BATON1) */
	int temp_dc;		/* температура батареи, 0,1 °C (INT_MIN — не измерена) */
	bool hot;		/* заряд остановлен по перегреву */
	int last_pct, quiet_polls;
	bool last_chr, last_charging, last_full, last_capped;
	struct mutex key_lock;
	void __iomem *eint;
	int eirq;
	bool irq_mode;
	unsigned int irq_burst;
	unsigned int int_con0_orig, int_con1_orig;	/* что включил загрузчик: восстановить при выключении режима */
	unsigned long irq_burst_t;
};

static struct mt6323_chg *g_chg;	/* для параметра key_irq */
static bool key_irq;

static void upd(struct mt6323_chg *c, u32 reg, u32 mask, u32 shift, u32 val)
{
	regmap_update_bits(c->rm, reg, mask << shift, val << shift);
}

static void chg_set_limit(struct mt6323_chg *c, int pct)
{
	int i;

	pct = clamp(pct, 0, 100);
	for (i = 0; i < ARRAY_SIZE(cv_map) - 1; i++)
		if (pct >= cv_map[i].pct)
			break;
	c->end_thr = pct;
	c->cv_mv = cv_map[i].mv;
	c->cv_code = cv_map[i].code;
	if (c->charging)
		upd(c, CHR_CON3, 0x1f, 0, c->cv_code);
}

/* ch: 0 BATSNS, 1 ISENSE, 2 VCDT, 3 BATON1; возвращает мВ на входе АЦП (с учётом делителя 4 для BATSNS/ISENSE) */
static int adc_read_mv(struct mt6323_chg *c, int idx)
{
	static const int chan[4] = { 7, 6, 4, 5 };
	unsigned int v;
	int i;

	upd(c, AUXADC_CON11, 1, 4, 1);		/* VBUF_EN */
	regmap_update_bits(c->rm, AUXADC_CON22, BIT(chan[idx]), 0);
	regmap_update_bits(c->rm, AUXADC_CON22, BIT(chan[idx]), BIT(chan[idx]));
	msleep(2);
	for (i = 0; i < 50; i++) {
		regmap_read(c->rm, AUXADC_ADC(idx), &v);
		if (v & ADC_RDY)
			break;
		msleep(1);
	}
	if (!(v & ADC_RDY))
		return -ETIMEDOUT;
	v &= ADC_OUT;
	return (v * 1800 * ((idx < 2) ? 4 : 1)) >> 15;
}

static void chg_hw_init(struct mt6323_chg *c)
{
	upd(c, CHR_CON13, 0xf, 0, 0);	/* CHRWDT_TD = 4 с */
	upd(c, CHR_CON15, 1, 0, 1);	/* CHRWDT_INT_EN */
	upd(c, CHR_CON13, 1, 4, 1);	/* CHRWDT_EN */
	upd(c, CHR_CON13, 1, 8, 1);	/* CHRWDT_WR */
	upd(c, CHR_CON23, 1, 1, 0);	/* VCDT_MODE */
	upd(c, CHR_CON0, 1, 0, 1);	/* VCDT_HV_EN */
	upd(c, CHR_CON16, 1, 3, 0);	/* USBDL_SET */
	upd(c, CHR_CON16, 1, 2, 1);	/* USBDL_RST */
	upd(c, CHR_CON18, 1, 0, 1);	/* BC11_BB_CTRL */
	upd(c, CHR_CON18, 1, 1, 1);	/* BC11_RST */
	upd(c, CHR_CON23, 1, 2, 1);	/* CSDAC_MODE */
	upd(c, CHR_CON6, 1, 0, 1);	/* VBAT_OV_EN */
	upd(c, CHR_CON6, 7, 1, 1);	/* VBAT_OV_VTH = 4.3 В */
	upd(c, CHR_CON7, 1, 0, 1);	/* BATON_EN */
	upd(c, CHR_CON7, 1, 1, 0);	/* BATON_HT_EN */
	upd(c, CHR_CON23, 1, 7, 1);	/* ULC_DET_EN */
	upd(c, CHR_CON22, 0x3f, 0, 1);	/* LOW_ICH_DB */
}

static void chg_kick_wdt(struct mt6323_chg *c)
{
	upd(c, CHR_CON13, 0xf, 0, 0);
	upd(c, CHR_CON13, 1, 8, 1);
	upd(c, CHR_CON15, 1, 0, 1);
	upd(c, CHR_CON13, 1, 4, 1);
	upd(c, CHR_CON15, 1, 1, 1);
}

static void chg_set_enable(struct mt6323_chg *c, bool en)
{
	if (en) {
		upd(c, CHR_CON4, 0xf, 0, c->cs_idx);	/* CS_VTH */
		upd(c, CHR_CON3, 0x1f, 0, c->cv_code);	/* VBAT_CV_VTH (4,2 В или ограничение заряда) */
		upd(c, CHR_CON21, 7, 0, 4);		/* CSDAC_DLY */
		upd(c, CHR_CON21, 7, 4, 1);		/* CSDAC_STP */
		upd(c, CHR_CON20, 7, 0, 1);		/* CSDAC_STP_INC */
		upd(c, CHR_CON20, 7, 4, 2);		/* CSDAC_STP_DEC */
		upd(c, CHR_CON2, 1, 3, 1);		/* CS_EN */
		upd(c, CHR_CON23, 1, 6, 1);		/* HWCV_EN */
		upd(c, CHR_CON2, 1, 1, 1);		/* VBAT_CV_EN */
		upd(c, CHR_CON0, 1, 3, 1);		/* CSDAC_EN */
		upd(c, CHR_CON0, 1, 4, 1);		/* CHR_EN */
	} else {
		upd(c, CHR_CON15, 1, 0, 0);
		upd(c, CHR_CON13, 1, 4, 0);
		upd(c, CHR_CON0, 1, 3, 0);
		upd(c, CHR_CON0, 1, 4, 0);
		upd(c, CHR_CON23, 1, 6, 0);
	}
	c->charging = en;
}

static int vbat_to_pct(int mv);

/*
 * Термистор батареи: NTC 10 кОм, таблица из стокового ядра (найдена в бинарнике по шаблону: -20..60 °C, шаг 5,
 * 25 °C = 10000 Ом, CUST_TABT_NUMBER 17). Делитель: подтяжка RBAT_PULL_UP_R к 1,8 В. Значение подтяжки в исходниках
 * не сохранилось; 16,9 кОм — эталон MTK для NTC 10 кОм. Из правдоподобных вариантов (16,9/24/39 кОм) он даёт самую
 * высокую оценку температуры, поэтому защита от перегрева (как в стоке: стоп > 50 °C, возобновление < 47 °C)
 * не может сработать позже реального перегрева. Замер 2026-12-09 при заряде: 552 мВ -> ~33 °C.
 */
#define RBAT_PULL_UP_OHM	16900
#define RBAT_PULL_UP_MV		1800
#define TBAT_STOP_DC		500
#define TBAT_RESUME_DC		470
static const int ntc_ohm[17] = { 68237, 53650, 42506, 33892, 27219, 22021, 17926, 14674, 12081, 10000,
				 8315, 6948, 5834, 4917, 4161, 3535, 3014 };	/* -20..60 °C */

static int baton_to_temp_dc(int mv)
{
	int r, i;

	if (mv <= 0 || mv >= RBAT_PULL_UP_MV)
		return INT_MIN;
	r = RBAT_PULL_UP_OHM * mv / (RBAT_PULL_UP_MV - mv);
	if (r >= ntc_ohm[0])
		return -200;
	for (i = 1; i < ARRAY_SIZE(ntc_ohm); i++)
		if (r >= ntc_ohm[i])	/* между i-1 и i: линейная интерполяция по сопротивлению */
			return (-20 + 5 * (i - 1)) * 10 + 50 * (ntc_ohm[i - 1] - r) / (ntc_ohm[i - 1] - ntc_ohm[i]);
	return 600 + 1;			/* выше таблицы: > 60 °C */
}

static void chg_work(struct work_struct *w)
{
	struct mt6323_chg *c = container_of(w, struct mt6323_chg, work.work);
	unsigned int con0, con7;
	bool chr_in, batt_in;
	int vb, vi;

	mutex_lock(&c->lock);
	regmap_read(c->rm, CHR_CON0, &con0);
	regmap_read(c->rm, CHR_CON7, &con7);
	chr_in = con0 & CHRDET;
	batt_in = !(con7 & BATON_UNDET);

	vb = adc_read_mv(c, 0);
	vi = adc_read_mv(c, 1);
	if (vb > 0)
		c->vbat_mv = vb;
	c->ichg_ma = (vb > 0 && vi > 0 && vi > vb) ? ((vi - vb) * 1000) / R_SENSE_MOHM : 0;
	c->vchr_mv = max(adc_read_mv(c, 2), 0) * 369 / 39;
	c->baton_mv = adc_read_mv(c, 3);
	c->temp_dc = baton_to_temp_dc(c->baton_mv);
	if (c->temp_dc != INT_MIN) {
		if (!c->hot && c->temp_dc > TBAT_STOP_DC) {
			c->hot = true;
			dev_warn(c->dev, "батарея %d.%d °C — заряд остановлен\n", c->temp_dc / 10, c->temp_dc % 10);
		} else if (c->hot && c->temp_dc < TBAT_RESUME_DC) {
			c->hot = false;
			dev_info(c->dev, "батарея остыла (%d.%d °C) — заряд возобновлён\n", c->temp_dc / 10, c->temp_dc % 10);
		}
	}

	if (c->inhibit && c->vbat_mv > 0 && c->vbat_mv < INHIBIT_MIN_MV) {
		c->inhibit = false;
		dev_warn(c->dev, "батарея %d мВ — режим inhibit-charge отменён\n", c->vbat_mv);
	}
	if (!chr_in || !batt_in || c->hot || c->inhibit) {
		if (c->charging)
			chg_set_enable(c, false);
		if (!chr_in || !batt_in)
			c->full = false;
		c->capped = false;
	} else {
		bool cv_full = c->cv_mv >= 4200;	/* «полный заряд» по току — только при обычном CV; с ограничением — предел */

		if (c->full && (c->vbat_mv < VBAT_RECHARGE_MV || !cv_full))
			c->full = false;
		c->capped = !cv_full && c->vbat_mv >= c->cv_mv - CAP_MARGIN_MV;
		c->cv_polls = (c->charging && cv_full && c->vbat_mv >= 4180) ? c->cv_polls + 1 : 0;
		/* ток измеряется грубо (по разности АЦП), поэтому дополнительно: 30 мин у 4.18 В и выше = заряжено */
		if (!c->full && c->charging && cv_full && ((c->vbat_mv >= FULL_VBAT_MV && c->ichg_ma < FULL_CURRENT_MA) || c->cv_polls >= 900)) {
			c->cv_polls = 0;
			c->full = true;
			chg_set_enable(c, false);
		}
		if (!c->full) {
			if (!c->charging)
				chg_set_enable(c, true);
			else
				chg_kick_wdt(c);
		}
	}
	/*
	 * Уведомлять (uevent -> udev, UPower) только при изменении состояния или процента, плюс раз в минуту —
	 * раньше событие уходило каждые 2 с и будило пользовательское пространство впустую.
	 */
	{
		int pct = c->full ? 100 : vbat_to_pct(c->vbat_mv);
		bool changed = chr_in != c->last_chr || c->charging != c->last_charging || c->full != c->last_full ||
			       c->capped != c->last_capped || pct != c->last_pct;
		unsigned int period = chr_in ? 2 : 10;	/* без зарядника: опрос раз в 10 с (WDT заряда кормить не нужно) */

		c->quiet_polls += period;
		if (changed || c->quiet_polls >= 60) {
			c->last_chr = chr_in;
			c->last_charging = c->charging;
			c->last_full = c->full;
			c->last_capped = c->capped;
			c->last_pct = pct;
			c->quiet_polls = 0;
			mutex_unlock(&c->lock);
			power_supply_changed(c->batt);
			power_supply_changed(c->mains);
		} else {
			mutex_unlock(&c->lock);
		}
		schedule_delayed_work(&c->work, period * HZ);
	}
}

static ssize_t baton_mv_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct mt6323_chg *c = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", c->baton_mv);
}
static DEVICE_ATTR_RO(baton_mv);

/* кнопки питания/«домой» PMIC: IRQ PMIC в DT нет, поэтому опрос */
static void key_report(struct mt6323_chg *c)
{
	unsigned int v;

	mutex_lock(&c->key_lock);
	if (!regmap_read(c->rm, CHRSTATUS, &v)) {
		bool pwr = !(v & BIT(1)), home = !(v & BIT(2));

		if (pwr != c->pwr_down) {
			c->pwr_down = pwr;
			input_report_key(c->keys, KEY_POWER, pwr);
			input_sync(c->keys);
		}
		if (home != c->home_down) {
			c->home_down = home;
			input_report_key(c->keys, KEY_VOLUMEUP, home);
			input_sync(c->keys);
		}
	}
	mutex_unlock(&c->key_lock);
}

static void key_poll(struct work_struct *w)
{
	struct mt6323_chg *c = container_of(w, struct mt6323_chg, key_work.work);

	key_report(c);
	if (!READ_ONCE(c->irq_mode))
		schedule_delayed_work(&c->key_work, msecs_to_jiffies(KEY_POLL_MS));
}

static irqreturn_t key_hardirq(int irq, void *d)
{
	struct mt6323_chg *c = d;

	if (!(readl(c->eint + EINT_STA) & EINT_PMIC))
		return IRQ_NONE;
	writel(EINT_PMIC, c->eint + EINT_MASK_SET);	/* уровень держится, пока PMIC не сброшен — сбросим в потоке */
	writel(EINT_PMIC, c->eint + EINT_INTACK);
	return IRQ_WAKE_THREAD;
}

static irqreturn_t key_thread(int irq, void *d)
{
	struct mt6323_chg *c = d;
	unsigned int s0 = 0, s1 = 0;

	regmap_read(c->rm, PMIC_INT_STATUS0, &s0);
	regmap_read(c->rm, PMIC_INT_STATUS1, &s1);
	if (s0)
		regmap_write(c->rm, PMIC_INT_STATUS0, s0);	/* W1C */
	if (s1)
		regmap_write(c->rm, PMIC_INT_STATUS1, s1);
	key_report(c);

	if (time_after(jiffies, c->irq_burst_t + HZ)) {
		c->irq_burst_t = jiffies;
		c->irq_burst = 0;
	}
	if (++c->irq_burst > 50) {	/* шторм: линию не отпускаем, кнопки — снова опросом */
		dev_err(c->dev, "шторм прерываний PMIC (STATUS0=%04x STATUS1=%04x) — кнопки снова опросом\n", s0, s1);
		regmap_write(c->rm, PMIC_INT_CON0_CLR, PMIC_INT_PWRKEY & ~c->int_con0_orig);
		regmap_write(c->rm, PMIC_INT_CON1_CLR, PMIC_INT_FCHRKEY & ~c->int_con1_orig);
		regmap_write(c->rm, PMIC_INT_CON0_SET, c->int_con0_orig);
		regmap_write(c->rm, PMIC_INT_CON1_SET, c->int_con1_orig);
		WRITE_ONCE(c->irq_mode, false);
		key_irq = false;
		schedule_delayed_work(&c->key_work, 0);
		return IRQ_HANDLED;
	}
	writel(EINT_PMIC, c->eint + EINT_MASK_CLR);
	return IRQ_HANDLED;
}

static int key_irq_enable(struct mt6323_chg *c)
{
	struct of_phandle_args a = { .args_count = 3, .args = { 0 /* GIC_SPI */, 113, IRQ_TYPE_LEVEL_HIGH } };
	unsigned int s;
	int ret;

	if (c->irq_mode || !c->keys)
		return 0;
	if (!c->eint) {
		a.np = of_find_compatible_node(NULL, NULL, "mediatek,mt6577-sysirq");
		if (!a.np)
			return -ENODEV;
		c->eirq = irq_create_of_mapping(&a);
		of_node_put(a.np);
		c->eint = devm_ioremap(c->dev, EINT_BASE, 0x1000);
		if (!c->eirq || !c->eint)
			return -ENOMEM;
		/* канал 25: уровень, активный высокий, домен AP; маска снимается после request_irq */
		writel(EINT_PMIC, c->eint + EINT_MASK_SET);
		writel(EINT_PMIC, c->eint + EINT_SENS_SET);
		writel(EINT_PMIC, c->eint + EINT_POL_SET);
		writel(readl(c->eint + EINT_D0_EN) | EINT_PMIC, c->eint + EINT_D0_EN);
		ret = devm_request_threaded_irq(c->dev, c->eirq, key_hardirq, key_thread, 0, "mt6323-keys", c);
		if (ret)
			return ret;
	}
	/*
	 * Только кнопки: загрузчик оставляет включёнными и другие источники (INT_CON0 = 0x0f30), среди них BVALID_DET —
	 * его статус держится, пока подключён USB, и линия INT не отпускается (шторм, 2026-12-09).
	 */
	regmap_read(c->rm, PMIC_INT_CON0, &c->int_con0_orig);
	regmap_read(c->rm, PMIC_INT_CON1, &c->int_con1_orig);
	regmap_write(c->rm, PMIC_INT_CON0_CLR, 0xffff & ~PMIC_INT_PWRKEY);
	regmap_write(c->rm, PMIC_INT_CON1_CLR, 0xffff & ~PMIC_INT_FCHRKEY);
	regmap_write(c->rm, PMIC_INT_CON0_SET, PMIC_INT_PWRKEY);
	regmap_write(c->rm, PMIC_INT_CON1_SET, PMIC_INT_FCHRKEY);
	if (!regmap_read(c->rm, PMIC_INT_STATUS0, &s) && s)
		regmap_write(c->rm, PMIC_INT_STATUS0, s);
	if (!regmap_read(c->rm, PMIC_INT_STATUS1, &s) && s)
		regmap_write(c->rm, PMIC_INT_STATUS1, s);
	WRITE_ONCE(c->irq_mode, true);
	c->irq_burst = 0;
	cancel_delayed_work_sync(&c->key_work);
	key_report(c);
	writel(EINT_PMIC, c->eint + EINT_INTACK);
	writel(EINT_PMIC, c->eint + EINT_MASK_CLR);
	dev_info(c->dev, "кнопки: по прерыванию PMIC (EINT 25)\n");
	return 0;
}

static void key_irq_disable(struct mt6323_chg *c)
{
	if (!c->irq_mode)
		return;
	writel(EINT_PMIC, c->eint + EINT_MASK_SET);
	synchronize_irq(c->eirq);
	regmap_write(c->rm, PMIC_INT_CON0_CLR, 0xffff & ~c->int_con0_orig);
	regmap_write(c->rm, PMIC_INT_CON1_CLR, 0xffff & ~c->int_con1_orig);
	regmap_write(c->rm, PMIC_INT_CON0_SET, c->int_con0_orig);
	regmap_write(c->rm, PMIC_INT_CON1_SET, c->int_con1_orig);
	WRITE_ONCE(c->irq_mode, false);
	schedule_delayed_work(&c->key_work, 0);
	dev_info(c->dev, "кнопки: опрос каждые %d мс\n", KEY_POLL_MS);
}

static int key_irq_param_set(const char *val, const struct kernel_param *kp)
{
	int ret = param_set_bool(val, kp);

	if (ret || !g_chg)
		return ret;
	if (key_irq) {
		ret = key_irq_enable(g_chg);
		if (ret)
			key_irq = false;
	} else {
		key_irq_disable(g_chg);
	}
	return ret;
}

static const struct kernel_param_ops key_irq_ops = { .set = key_irq_param_set, .get = param_get_bool };
module_param_cb(key_irq, &key_irq_ops, &key_irq, 0644);
MODULE_PARM_DESC(key_irq, "кнопки питания и VOL+ по прерыванию PMIC (EINT 25) вместо опроса");

/* простая кривая напряжение -> процент для Li-Po 4.2 В (покоящееся напряжение) */
static int vbat_to_pct(int mv)
{
	static const struct { int mv, pct; } t[] = {
		{ 3300, 0 }, { 3400, 2 }, { 3500, 6 }, { 3600, 12 }, { 3650, 20 }, { 3700, 30 }, { 3750, 40 },
		{ 3800, 50 }, { 3860, 60 }, { 3920, 70 }, { 4000, 80 }, { 4100, 90 }, { 4200, 100 },
	};
	int i;

	if (mv <= t[0].mv)
		return 0;
	for (i = 1; i < ARRAY_SIZE(t); i++)
		if (mv < t[i].mv)
			return t[i - 1].pct + (t[i].pct - t[i - 1].pct) * (mv - t[i - 1].mv) / (t[i].mv - t[i - 1].mv);
	return 100;
}

static int batt_get(struct power_supply *psy, enum power_supply_property p, union power_supply_propval *v)
{
	struct mt6323_chg *c = power_supply_get_drvdata(psy);
	unsigned int con0;

	switch (p) {
	case POWER_SUPPLY_PROP_STATUS:
		regmap_read(c->rm, CHR_CON0, &con0);
		v->intval = c->charging && !c->capped ? POWER_SUPPLY_STATUS_CHARGING :
			    c->full ? POWER_SUPPLY_STATUS_FULL :
			    (con0 & CHRDET) ? POWER_SUPPLY_STATUS_NOT_CHARGING : POWER_SUPPLY_STATUS_DISCHARGING;
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		v->intval = 1;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		v->intval = c->vbat_mv * 1000;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		v->intval = c->charging ? c->ichg_ma * 1000 : 0;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		if (c->temp_dc == INT_MIN)
			return -ENODATA;
		v->intval = c->temp_dc;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		v->intval = c->hot ? POWER_SUPPLY_HEALTH_OVERHEAT : POWER_SUPPLY_HEALTH_GOOD;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
		v->intval = c->full ? 100 : vbat_to_pct(c->vbat_mv);
		break;
	case POWER_SUPPLY_PROP_TECHNOLOGY:
		v->intval = POWER_SUPPLY_TECHNOLOGY_LION;
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		v->intval = cs_table[c->cs_idx] * 1000;
		break;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		v->intval = c->end_thr;
		break;
	case POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR:
		v->intval = c->inhibit ? POWER_SUPPLY_CHARGE_BEHAVIOUR_INHIBIT_CHARGE : POWER_SUPPLY_CHARGE_BEHAVIOUR_AUTO;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:	/* ёмкость по данным стока (batterystats): 3500 мА·ч */
	case POWER_SUPPLY_PROP_CHARGE_FULL:
		v->intval = BATT_DESIGN_UAH;
		break;
	case POWER_SUPPLY_PROP_CHARGE_NOW:
		v->intval = (c->full ? 100 : vbat_to_pct(c->vbat_mv)) * (BATT_DESIGN_UAH / 100);
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN:
		v->intval = 4200000;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MIN_DESIGN:
		v->intval = 3300000;
		break;
	default:
		return -EINVAL;
	}
	return 0;
}

static int batt_set(struct power_supply *psy, enum power_supply_property p, const union power_supply_propval *v)
{
	struct mt6323_chg *c = power_supply_get_drvdata(psy);
	int i, best = 15;

	switch (p) {
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		for (i = 0; i < 16; i++)	/* наибольший ток, не превышающий запрошенный */
			if (cs_table[i] * 1000 <= v->intval) {
				best = i;
				break;
			}
		mutex_lock(&c->lock);
		c->cs_idx = best;
		if (c->charging)
			upd(c, CHR_CON4, 0xf, 0, best);
		mutex_unlock(&c->lock);
		return 0;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		if (v->intval < 0 || v->intval > 100)
			return -EINVAL;
		mutex_lock(&c->lock);
		chg_set_limit(c, v->intval);
		mutex_unlock(&c->lock);
		mod_delayed_work(system_percpu_wq, &c->work, 0);
		return 0;
	case POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR:
		if (v->intval != POWER_SUPPLY_CHARGE_BEHAVIOUR_AUTO && v->intval != POWER_SUPPLY_CHARGE_BEHAVIOUR_INHIBIT_CHARGE)
			return -EINVAL;
		mutex_lock(&c->lock);
		c->inhibit = v->intval == POWER_SUPPLY_CHARGE_BEHAVIOUR_INHIBIT_CHARGE;
		mutex_unlock(&c->lock);
		mod_delayed_work(system_percpu_wq, &c->work, 0);
		return 0;
	default:
		return -EINVAL;
	}
}

static int batt_writeable(struct power_supply *psy, enum power_supply_property p)
{
	return p == POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX || p == POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD ||
	       p == POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR;
}

static const enum power_supply_property batt_props[] = {
	POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW, POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_HEALTH, POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX, POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
	POWER_SUPPLY_PROP_CHARGE_BEHAVIOUR, POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL, POWER_SUPPLY_PROP_CHARGE_NOW, POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN,
	POWER_SUPPLY_PROP_VOLTAGE_MIN_DESIGN,
};

static const struct power_supply_desc batt_desc = {
	.name = "battery", .type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = batt_props, .num_properties = ARRAY_SIZE(batt_props),
	.get_property = batt_get, .set_property = batt_set, .property_is_writeable = batt_writeable,
	.charge_behaviours = BIT(POWER_SUPPLY_CHARGE_BEHAVIOUR_AUTO) | BIT(POWER_SUPPLY_CHARGE_BEHAVIOUR_INHIBIT_CHARGE),
};

static int mains_get(struct power_supply *psy, enum power_supply_property p, union power_supply_propval *v)
{
	struct mt6323_chg *c = power_supply_get_drvdata(psy);
	unsigned int con0;

	switch (p) {
	case POWER_SUPPLY_PROP_ONLINE:
		regmap_read(c->rm, CHR_CON0, &con0);
		v->intval = !!(con0 & CHRDET);
		return 0;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		v->intval = c->vchr_mv * 1000;
		return 0;
	default:
		return -EINVAL;
	}
}

static const enum power_supply_property mains_props[] = { POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_VOLTAGE_NOW };

static const struct power_supply_desc mains_desc = {
	.name = "charger", .type = POWER_SUPPLY_TYPE_USB,
	.properties = mains_props, .num_properties = ARRAY_SIZE(mains_props), .get_property = mains_get,
};

static int mt6323_chg_probe(struct platform_device *pdev)
{
	struct mt6397_chip *chip = dev_get_drvdata(pdev->dev.parent);
	struct power_supply_config cfg = {};
	struct mt6323_chg *c;

	c = devm_kzalloc(&pdev->dev, sizeof(*c), GFP_KERNEL);
	if (!c)
		return -ENOMEM;
	c->dev = &pdev->dev;
	c->rm = chip->regmap;
	c->cs_idx = 12;			/* 450 мА: безопасно для порта USB 500 мА */
	chg_set_limit(c, charge_limit < 60 ? 100 : charge_limit);	/* вне 60..100 — обычный заряд до 4,2 В */
	mutex_init(&c->lock);
	platform_set_drvdata(pdev, c);

	chg_hw_init(c);
	cfg.drv_data = c;
	c->batt = devm_power_supply_register(&pdev->dev, &batt_desc, &cfg);
	if (IS_ERR(c->batt))
		return PTR_ERR(c->batt);
	c->mains = devm_power_supply_register(&pdev->dev, &mains_desc, &cfg);
	if (IS_ERR(c->mains))
		return PTR_ERR(c->mains);
	c->last_pct = -1;
	mutex_init(&c->key_lock);
	c->temp_dc = INT_MIN;
	device_create_file(&pdev->dev, &dev_attr_baton_mv);

	c->keys = devm_input_allocate_device(&pdev->dev);
	if (!c->keys)
		return -ENOMEM;
	c->keys->name = "mt6323-pwrkey";
	c->keys->id.bustype = BUS_HOST;
	input_set_capability(c->keys, EV_KEY, KEY_POWER);
	input_set_capability(c->keys, EV_KEY, KEY_VOLUMEUP);
	if (input_register_device(c->keys))
		c->keys = NULL;

	INIT_DELAYED_WORK(&c->work, chg_work);
	schedule_delayed_work(&c->work, HZ);
	if (c->keys) {
		INIT_DELAYED_WORK(&c->key_work, key_poll);
		schedule_delayed_work(&c->key_work, HZ);
		g_chg = c;
		if (key_irq && key_irq_enable(c))
			key_irq = false;
	}
	return 0;
}

static void mt6323_chg_remove(struct platform_device *pdev)
{
	struct mt6323_chg *c = platform_get_drvdata(pdev);

	cancel_delayed_work_sync(&c->work);
	if (c->keys)
		cancel_delayed_work_sync(&c->key_work);
}

static struct platform_driver mt6323_chg_drv = {
	.probe = mt6323_chg_probe,
	.remove = mt6323_chg_remove,
	.driver = { .name = "mt6323-charger" },
};
module_platform_driver(mt6323_chg_drv);

MODULE_ALIAS("platform:mt6323-charger");
MODULE_DESCRIPTION("MediaTek MT6323 PMIC charger and battery meter (ZH960)");
MODULE_LICENSE("GPL");
