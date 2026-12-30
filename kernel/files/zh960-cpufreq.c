// SPDX-License-Identifier: GPL-2.0
/*
 * cpufreq + датчик температуры SoC для MT6582 (ZH960).
 *
 * Частота — переключение ARMPLL по стоковому mt_cpufreq.c (mt_cpufreq_set):
 *   TOP_CKDIV1_CPU = 0x0a, мультиплексор CPU -> MAINPLL, ARMPLL_CON1 = новый PCW/постделитель, 30 мкс,
 *   мультиплексор -> ARMPLL, TOP_CKDIV1_CPU = 0.
 * Все 4 ядра CA7 тактируются от одного ARMPLL — одна политика на все CPU.
 *
 * Напряжение — VPROC в MT6323 (VPROC_CON9/CON10, 0,7 В + 6,25 мВ * код). Таблица пар из стокового ядра:
 *   598/747,5/1040 МГц — 1,15 В; 1196 МГц — 1,20 В; 1300 МГц — 1,25 В.
 * Загрузчик оставляет 1040 МГц и 1,15 В. Повышение: сначала напряжение, потом частота; понижение — наоборот.
 *
 * Температура — встроенные датчики TS1/TS2 через канал 11 AUXADC, калибровка из efuse (формула стокового mtk_thermal).
 * Частоты выше 1040 МГц доступны только при рабочем датчике И параметре max_khz > 1040000 (по умолчанию выключено).
 * Троттлинг: >= hot_mc — на ступень вниз раз в секунду, >= critical — минимум, >= 110 °C — аварийное выключение.
 *
 * Регистры: INFRACFG_AO 0x10001000 (+0x000 TOP_CKMUXSEL [3:2]: 1 ARMPLL, 2 MAINPLL; +0x008 TOP_CKDIV1_CPU),
 *           APMIXEDSYS 0x10209000 (+0x204 ARMPLL_CON1: [31] смена PCW, [26:24] постделитель 2^n, [20:0] PCW,
 *           f = 26 МГц * PCW / 2^14 / 2^n; +0x600 TS_CON0 [7:6] = 0 включает буфер датчика, +0x604 TS_CON1 — выбор датчика),
 *           AUXADC 0x11001000, efuse 0x10206000 (+0x100, +0x104 — калибровка датчиков).
 */
#include <linux/clk.h>
#include <linux/cpu.h>
#include <linux/cpufreq.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/mfd/mt6323/registers.h>
#include <linux/mfd/mt6397/core.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/pm_qos.h>
#include <linux/reboot.h>
#include <linux/regmap.h>
#include <linux/spinlock.h>
#include <linux/thermal.h>
#include <linux/workqueue.h>
#include <dt-bindings/clock/mediatek,mt6582-clk.h>

#define INFRACFG_AO	0x10001000
#define APMIXEDSYS	0x10209000
#define AUXADC		0x11001000
#define EFUSE		0x10206000

#define TOP_CKMUXSEL	0x000
#define TOP_CKDIV1_CPU	0x008
#define ARMPLL_CON1	0x204
#define TS_CON0		0x600
#define TS_CON1		0x604

#define AUXADC_CON1_SET	0x008
#define AUXADC_CON1_CLR	0x00c
#define AUXADC_DATA(ch)	(0x014 + (ch) * 4)
#define TS_CHANNEL	11
#define AUXADC_READY	BIT(12)

#define MUX_ARMPLL	0x4
#define MUX_MAINPLL	0x8

#define VSEL_MASK	0x7f
#define VSEL_1150	0x48
#define VSEL_1200	0x50
#define VSEL_1250	0x58

#define BOOT_IDX	2		/* 1040 МГц — то, что оставляет загрузчик */
#define POLL_MS		1000
#define SHUTDOWN_MC	110000

struct zh960_opp {
	unsigned int khz;
	u8 vsel;
};

static const struct zh960_opp opps[] = {
	{  598000, VSEL_1150 },
	{  747500, VSEL_1150 },
	{ 1040000, VSEL_1150 },
	{ 1196000, VSEL_1200 },
	{ 1300000, VSEL_1250 },
};

static struct cpufreq_frequency_table freq_table[ARRAY_SIZE(opps) + 1];

static unsigned int max_khz = 1040000;
static int hot_mc = 80000;

static void __iomem *infra, *apmixed, *auxadc;
static struct regmap *pmic;
static struct clk *adc_clk;
static DEFINE_SPINLOCK(mux_lock);
static DEFINE_MUTEX(dvfs_mutex);	/* пара частота/напряжение */
static DEFINE_MUTEX(cap_mutex);		/* потолок частоты */
static struct freq_qos_request max_req;
static bool max_req_added, frozen;
static u8 cur_vsel = VSEL_1150;

/* датчик */
static struct {
	int degc, k, gain, vts[2];
} cal;
static bool sensor_ok;			/* калибровка прочитана, AUXADC тактируется */
static int temp_mc[2], temp_max_mc;
static int bad_reads, critical_reads;
static unsigned int thermal_idx = ARRAY_SIZE(opps) - 1;
static struct thermal_zone_device *tzd;
static struct delayed_work poll_work;

/* ARMPLL_CON1 для частоты — формула mt_cpufreq_set() */
static u32 armpll_con1(unsigned int khz)
{
	if (khz >= 1001000)
		return 0x8009a000 + ((khz - 1001000) / 13000) * 0x2000;
	if (khz >= 500500)
		return 0x8109a000 + ((khz - 500500) / 6500) * 0x2000;
	if (khz >= 250250)
		return 0x8209a000 + ((khz - 250250) / 3250) * 0x2000;
	return 0x8309a000 + ((khz - 125125) / 1625) * 0x2000;
}

static unsigned int armpll_khz(u32 con1)
{
	u64 pcw = con1 & 0x1fffff;
	unsigned int div = (con1 >> 24) & 0x7;

	return (unsigned int)((26000ULL * pcw >> 14) >> div);
}

static unsigned int zh960_get(unsigned int cpu)
{
	if ((readl(infra + TOP_CKMUXSEL) & 0xc) != MUX_ARMPLL)
		return 0;
	return armpll_khz(readl(apmixed + ARMPLL_CON1));
}

static void set_armpll(unsigned int khz)
{
	u32 mux, con1 = armpll_con1(khz);
	unsigned long flags;

	spin_lock_irqsave(&mux_lock, flags);
	mux = readl(infra + TOP_CKMUXSEL) & ~0xc;
	writel(0x0a, infra + TOP_CKDIV1_CPU);
	writel(mux | MUX_MAINPLL, infra + TOP_CKMUXSEL);
	writel(con1, apmixed + ARMPLL_CON1);
	mb();
	udelay(30);			/* PLL_SETTLE_TIME стока */
	writel(mux | MUX_ARMPLL, infra + TOP_CKMUXSEL);
	writel(0x00, infra + TOP_CKDIV1_CPU);
	spin_unlock_irqrestore(&mux_lock, flags);
}

static int set_vsel(u8 vsel)
{
	unsigned int rb;
	int ret;

	if (vsel == cur_vsel)
		return 0;
	if (!pmic)
		return -ENODEV;
	ret = regmap_update_bits(pmic, MT6323_VPROC_CON9, VSEL_MASK, vsel);
	if (!ret)
		ret = regmap_update_bits(pmic, MT6323_VPROC_CON10, VSEL_MASK, vsel);
	if (!ret)
		ret = regmap_read(pmic, MT6323_VPROC_CON9, &rb);
	if (!ret && (rb & VSEL_MASK) != vsel)
		ret = -EIO;
	if (ret) {
		pr_err_ratelimited("zh960-cpufreq: VPROC 0x%02x не установлено (%d)\n", vsel, ret);
		return ret;
	}
	cur_vsel = vsel;
	usleep_range(100, 200);		/* время нарастания */
	return 0;
}

/* вызывать под dvfs_mutex */
static int set_opp(unsigned int idx)
{
	const struct zh960_opp *o = &opps[idx];
	int ret;

	if (o->vsel > cur_vsel) {
		ret = set_vsel(o->vsel);
		if (ret)
			return ret;	/* без напряжения частоту не поднимаем */
		set_armpll(o->khz);
	} else {
		set_armpll(o->khz);
		set_vsel(o->vsel);	/* неудача понижения безопасна */
	}
	return 0;
}

static int zh960_target_index(struct cpufreq_policy *policy, unsigned int idx)
{
	int ret = 0;

	mutex_lock(&dvfs_mutex);
	if (!frozen)
		ret = set_opp(idx);
	mutex_unlock(&dvfs_mutex);
	return ret;
}

static unsigned int cap_khz(void)
{
	unsigned int khz = READ_ONCE(max_khz);

	if (!sensor_ok || !pmic || bad_reads >= 3)
		khz = min(khz, opps[BOOT_IDX].khz);
	khz = min(khz, opps[thermal_idx].khz);
	return max(khz, opps[0].khz);
}

static void cap_update(void)
{
	mutex_lock(&cap_mutex);
	if (max_req_added)
		freq_qos_update_request(&max_req, cap_khz());
	mutex_unlock(&cap_mutex);
}

static int sample_sensor(int ts)
{
	u32 data;
	int raw;

	writel(ts, apmixed + TS_CON1);
	writel(BIT(TS_CHANNEL), auxadc + AUXADC_CON1_CLR);
	usleep_range(100, 150);
	writel(BIT(TS_CHANNEL), auxadc + AUXADC_CON1_SET);
	usleep_range(1000, 1200);
	data = readl(auxadc + AUXADC_DATA(TS_CHANNEL));
	writel(BIT(TS_CHANNEL), auxadc + AUXADC_CON1_CLR);
	if (!(data & AUXADC_READY))
		return INT_MIN;
	raw = data & 0xfff;
	return cal.degc * 500 - (int)div_s64((s64)(raw - cal.vts[ts] - 3350) * 203450520, cal.k * cal.gain);
}

static bool read_temps(void)
{
	u32 con0 = readl(apmixed + TS_CON0), con1 = readl(apmixed + TS_CON1);
	int i, t[2];

	writel(con0 & ~0xc0, apmixed + TS_CON0);
	for (i = 0; i < 2; i++)
		t[i] = sample_sensor(i);
	writel(con1, apmixed + TS_CON1);

	for (i = 0; i < 2; i++)
		if (t[i] < -20000 || t[i] > 150000)
			return false;
	if (abs(t[0] - t[1]) > 15000)
		return false;
	temp_mc[0] = t[0];
	temp_mc[1] = t[1];
	WRITE_ONCE(temp_max_mc, max(t[0], t[1]));
	return true;
}

static void zh960_poll(struct work_struct *work)
{
	unsigned int old = thermal_idx;
	int hot = READ_ONCE(hot_mc), t;

	if (!read_temps()) {
		if (bad_reads < 3 && ++bad_reads == 3) {
			pr_err("zh960-cpufreq: датчик температуры не читается — не выше 1040 МГц\n");
			cap_update();
		}
		goto out;
	}
	if (bad_reads >= 3)
		old = UINT_MAX;		/* восстановился — пересчитать потолок */
	bad_reads = 0;
	t = temp_max_mc;

	if (t >= SHUTDOWN_MC) {
		if (++critical_reads == 3)
			hw_protection_trigger("zh960: перегрев SoC", 30000);
	} else {
		critical_reads = 0;
	}

	if (t >= hot + 10000)
		thermal_idx = 0;
	else if (t >= hot && thermal_idx > 0)
		thermal_idx--;
	else if (t < hot - 8000 && thermal_idx < ARRAY_SIZE(opps) - 1)
		thermal_idx++;

	if (thermal_idx != old) {
		if (thermal_idx < old && old != UINT_MAX)
			pr_warn_ratelimited("zh960-cpufreq: %d м°C — потолок %u кГц\n", t, opps[thermal_idx].khz);
		cap_update();
	}
out:
	queue_delayed_work(system_freezable_wq, &poll_work, msecs_to_jiffies(POLL_MS));
}

static int zh960_tz_get_temp(struct thermal_zone_device *tz, int *temp)
{
	if (bad_reads >= 3)
		return -EIO;
	*temp = READ_ONCE(temp_max_mc);
	return 0;
}

static const struct thermal_zone_device_ops zh960_tz_ops = {
	.get_temp = zh960_tz_get_temp,
};

static int __init sensor_init(void)
{
	struct of_phandle_args args = { .args_count = 1, .args = { CLK_PERI_AUXADC } };
	void __iomem *efuse;
	u32 b0, b1;
	int sign, slope, ge;

	efuse = ioremap(EFUSE, 0x200);
	if (!efuse)
		return -ENOMEM;
	b0 = readl(efuse + 0x100);
	b1 = readl(efuse + 0x104);
	iounmap(efuse);
	if (!(b0 & BIT(0)))
		return -ENODATA;	/* чип не откалиброван */

	cal.degc = (b0 >> 1) & 0x3f;
	sign = (b0 >> 7) & 1;
	slope = (b0 >> 26) & 0x3f;
	if (!((b1 >> 9) & 1))
		slope = 0;
	cal.k = sign ? 165 + slope : 165 - slope;
	cal.vts[0] = (b0 >> 17) & 0x1ff;
	cal.vts[1] = (b0 >> 8) & 0x1ff;
	ge = (b1 >> 22) & 0x3ff;
	cal.gain = 10000 + (ge - 512) * 10000 / 4096;

	args.np = of_find_compatible_node(NULL, NULL, "mediatek,mt6582-pericfg");
	if (!args.np)
		return -ENODEV;
	adc_clk = of_clk_get_from_provider(&args);
	of_node_put(args.np);
	if (IS_ERR(adc_clk))
		return PTR_ERR(adc_clk);
	auxadc = ioremap(AUXADC, 0x100);
	if (!auxadc || clk_prepare_enable(adc_clk))
		goto err;
	if (!read_temps()) {
		clk_disable_unprepare(adc_clk);
		goto err;
	}
	return 0;
err:
	if (auxadc)
		iounmap(auxadc);
	clk_put(adc_clk);
	return -EIO;
}

static void __init pmic_init(void)
{
	struct platform_device *pdev;
	struct device_node *np;
	struct mt6397_chip *chip;
	unsigned int v9, v10;

	np = of_find_compatible_node(NULL, NULL, "mediatek,mt6323");
	if (!np)
		return;
	pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pdev)
		return;
	chip = platform_get_drvdata(pdev);	/* ссылку на устройство держим: PMIC не выгружается */
	if (!chip || !chip->regmap)
		return;
	if (regmap_read(chip->regmap, MT6323_VPROC_CON9, &v9) ||
	    regmap_read(chip->regmap, MT6323_VPROC_CON10, &v10))
		return;
	v9 &= VSEL_MASK;
	v10 &= VSEL_MASK;
	if (v9 != v10 || v9 < VSEL_1150 || v9 > VSEL_1250) {
		pr_warn("zh960-cpufreq: неожиданное VPROC 0x%02x/0x%02x — напряжение не трогаем\n", v9, v10);
		return;
	}
	cur_vsel = v9;
	pmic = chip->regmap;
}

static int zh960_cpu_init(struct cpufreq_policy *policy)
{
	int ret;

	policy->freq_table = freq_table;
	policy->cpuinfo.transition_latency = 300 * NSEC_PER_USEC;
	policy->suspend_freq = opps[BOOT_IDX].khz;
	cpumask_setall(policy->cpus);	/* общий ARMPLL */
	policy->cur = zh960_get(policy->cpu);

	mutex_lock(&cap_mutex);
	ret = freq_qos_add_request(&policy->constraints, &max_req, FREQ_QOS_MAX, cap_khz());
	max_req_added = ret >= 0;
	mutex_unlock(&cap_mutex);
	return ret < 0 ? ret : 0;
}

static void zh960_cpu_exit(struct cpufreq_policy *policy)
{
	mutex_lock(&cap_mutex);
	if (max_req_added)
		freq_qos_remove_request(&max_req);
	max_req_added = false;
	mutex_unlock(&cap_mutex);
}

static struct cpufreq_driver zh960_cpufreq = {
	.name = "zh960-cpufreq",
	.flags = CPUFREQ_NEED_INITIAL_FREQ_CHECK,
	.verify = cpufreq_generic_frequency_table_verify,
	.target_index = zh960_target_index,
	.get = zh960_get,
	.init = zh960_cpu_init,
	.exit = zh960_cpu_exit,
	.suspend = cpufreq_generic_suspend,
};

/* перед перезагрузкой/выключением возвращаем состояние загрузчика */
static void zh960_restore(void)
{
	mutex_lock(&dvfs_mutex);
	frozen = true;
	set_opp(BOOT_IDX);
	mutex_unlock(&dvfs_mutex);
}

static int zh960_reboot(struct notifier_block *nb, unsigned long action, void *data)
{
	zh960_restore();
	return NOTIFY_DONE;
}

static struct notifier_block reboot_nb = { .notifier_call = zh960_reboot };

static int max_khz_set(const char *val, const struct kernel_param *kp)
{
	int ret = param_set_uint(val, kp);

	if (!ret)
		cap_update();
	return ret;
}

static const struct kernel_param_ops max_khz_ops = { .set = max_khz_set, .get = param_get_uint };
module_param_cb(max_khz, &max_khz_ops, &max_khz, 0644);
MODULE_PARM_DESC(max_khz, "потолок частоты, кГц (по умолчанию 1040000; 1196000/1300000 — с повышением напряжения)");
module_param(hot_mc, int, 0644);
MODULE_PARM_DESC(hot_mc, "порог троттлинга, м°C");

static int __init zh960_cpufreq_init(void)
{
	unsigned int cur, i;
	int ret;

	if (!of_machine_is_compatible("mediatek,mt6582"))
		return -ENODEV;
	for (i = 0; i < ARRAY_SIZE(opps); i++)
		freq_table[i].frequency = opps[i].khz;
	freq_table[i].frequency = CPUFREQ_TABLE_END;

	infra = ioremap(INFRACFG_AO, 0x100);
	apmixed = ioremap(APMIXEDSYS, 0x1000);
	if (!infra || !apmixed) {
		ret = -ENOMEM;
		goto err;
	}
	cur = zh960_get(0);
	for (i = 0; i < ARRAY_SIZE(opps); i++)
		if (opps[i].khz == cur)
			break;
	if (i == ARRAY_SIZE(opps)) {	/* незнакомая частота — не понимаем железо и ничего не трогаем */
		pr_err("zh960-cpufreq: неожиданная исходная частота %u кГц, драйвер не регистрируется\n", cur);
		ret = -ENODEV;
		goto err;
	}

	pmic_init();
	ret = sensor_init();
	sensor_ok = !ret;
	if (sensor_ok)
		pr_info("zh960-cpufreq: %u кГц, VPROC 0x%02x, TS1 %d м°C, TS2 %d м°C\n", cur, cur_vsel, temp_mc[0], temp_mc[1]);
	else
		pr_warn("zh960-cpufreq: датчик температуры недоступен (%d) — не выше 1040 МГц\n", ret);

	ret = cpufreq_register_driver(&zh960_cpufreq);
	if (ret)
		goto err_sensor;
	register_reboot_notifier(&reboot_nb);
	if (sensor_ok) {
		tzd = thermal_tripless_zone_device_register("zh960-soc", NULL, &zh960_tz_ops, NULL);
		if (IS_ERR(tzd))
			tzd = NULL;
		else if (thermal_zone_device_enable(tzd))
			pr_warn("zh960-cpufreq: thermal zone не включилась\n");
		INIT_DELAYED_WORK(&poll_work, zh960_poll);
		queue_delayed_work(system_freezable_wq, &poll_work, msecs_to_jiffies(POLL_MS));
	}
	return 0;
err_sensor:
	if (sensor_ok) {
		clk_disable_unprepare(adc_clk);
		clk_put(adc_clk);
		iounmap(auxadc);
	}
err:
	if (infra)
		iounmap(infra);
	if (apmixed)
		iounmap(apmixed);
	return ret;
}

static void __exit zh960_cpufreq_exit(void)
{
	if (sensor_ok)
		cancel_delayed_work_sync(&poll_work);
	if (tzd)
		thermal_zone_device_unregister(tzd);
	unregister_reboot_notifier(&reboot_nb);
	cpufreq_unregister_driver(&zh960_cpufreq);
	zh960_restore();		/* вернуть 1040 МГц / 1,15 В */
	if (sensor_ok) {
		clk_disable_unprepare(adc_clk);
		clk_put(adc_clk);
		iounmap(auxadc);
	}
	iounmap(infra);
	iounmap(apmixed);
}

module_init(zh960_cpufreq_init);
module_exit(zh960_cpufreq_exit);
MODULE_DESCRIPTION("MT6582 cpufreq + датчик температуры SoC (ZH960)");
MODULE_LICENSE("GPL");
