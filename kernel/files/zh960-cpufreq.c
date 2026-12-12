// SPDX-License-Identifier: GPL-2.0
/*
 * cpufreq для MT6582 (ZH960): переключение частоты ARMPLL по стоковому mt_cpufreq.c (mt_cpufreq_set):
 *   TOP_CKDIV1_CPU = 0x0a, мультиплексор CPU -> MAINPLL, ARMPLL_CON1 = новый PCW/постделитель, 30 мкс,
 *   мультиплексор -> ARMPLL, TOP_CKDIV1_CPU = 0.
 * Все 4 ядра CA7 тактируются от одного ARMPLL — одна политика на все CPU.
 *
 * Загрузчик оставляет ARMPLL на 1040 МГц (ARMPLL_CON1=0x000a0000) и VPROC = 0x48 = 1,15 В (MT6323 VPROC_CON9/10,
 * 0,7 В + 6,25 мВ * код) — стоковая пара DVFS_F2/DVFS_V2. Напряжение НЕ меняется: в таблице только частоты <= 1040 МГц,
 * для них 1,15 В — штатное (сток: F3/F4 при V2). Разгон до 1196/1300 МГц требует VPROC 1,20/1,25 В — отдельный шаг.
 *
 * Регистры: INFRACFG_AO 0x10001000 (+0x000 TOP_CKMUXSEL [3:2]: 1 ARMPLL, 2 MAINPLL; +0x008 TOP_CKDIV1_CPU),
 *           APMIXEDSYS 0x10209000 (+0x204 ARMPLL_CON1: [31] смена PCW, [26:24] постделитель 2^n, [20:0] PCW, f = 26 МГц * PCW / 2^14 / 2^n).
 */
#include <linux/cpu.h>
#include <linux/cpufreq.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/spinlock.h>

#define INFRACFG_AO	0x10001000
#define APMIXEDSYS	0x10209000
#define TOP_CKMUXSEL	0x000
#define TOP_CKDIV1_CPU	0x008
#define ARMPLL_CON1	0x204

#define MUX_ARMPLL	0x4
#define MUX_MAINPLL	0x8

static void __iomem *infra, *apmixed;
static DEFINE_SPINLOCK(dvfs_lock);

/* частоты стока (DVFS_F0..F4), кГц */
static struct cpufreq_frequency_table zh960_freqs[] = {
	{ .frequency = 598000 },
	{ .frequency = 747500 },
	{ .frequency = 1040000 },
	{ .frequency = CPUFREQ_TABLE_END },
};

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

static int zh960_target_index(struct cpufreq_policy *policy, unsigned int idx)
{
	unsigned int khz = zh960_freqs[idx].frequency;
	u32 mux, con1 = armpll_con1(khz);
	unsigned long flags;

	spin_lock_irqsave(&dvfs_lock, flags);
	mux = readl(infra + TOP_CKMUXSEL) & ~0xc;
	writel(0x0a, infra + TOP_CKDIV1_CPU);
	writel(mux | MUX_MAINPLL, infra + TOP_CKMUXSEL);
	writel(con1, apmixed + ARMPLL_CON1);
	mb();
	udelay(30);			/* PLL_SETTLE_TIME стока */
	writel(mux | MUX_ARMPLL, infra + TOP_CKMUXSEL);
	writel(0x00, infra + TOP_CKDIV1_CPU);
	spin_unlock_irqrestore(&dvfs_lock, flags);
	return 0;
}

static int zh960_cpu_init(struct cpufreq_policy *policy)
{
	policy->freq_table = zh960_freqs;
	policy->cpuinfo.transition_latency = 100 * NSEC_PER_USEC;
	cpumask_setall(policy->cpus);	/* общий ARMPLL */
	policy->cur = zh960_get(policy->cpu);
	return 0;
}

static struct cpufreq_driver zh960_cpufreq = {
	.name = "zh960-cpufreq",
	.flags = CPUFREQ_NEED_INITIAL_FREQ_CHECK,
	.verify = cpufreq_generic_frequency_table_verify,
	.target_index = zh960_target_index,
	.get = zh960_get,
	.init = zh960_cpu_init,
};

static int __init zh960_cpufreq_init(void)
{
	unsigned int cur;
	int ret;

	if (!of_machine_is_compatible("mediatek,mt6582"))
		return -ENODEV;
	infra = ioremap(INFRACFG_AO, 0x100);
	apmixed = ioremap(APMIXEDSYS, 0x1000);
	if (!infra || !apmixed) {
		ret = -ENOMEM;
		goto err;
	}
	cur = zh960_get(0);
	pr_info("zh960-cpufreq: ARMPLL_CON1=%08x MUX=%08x DIV=%08x -> %u кГц\n", readl(apmixed + ARMPLL_CON1),
		readl(infra + TOP_CKMUXSEL), readl(infra + TOP_CKDIV1_CPU), cur);
	if (cur != 1040000) {	/* загрузчик оставляет 1040 МГц — иначе не понимаем железо и ничего не трогаем */
		pr_err("zh960-cpufreq: неожиданная исходная частота, драйвер не регистрируется\n");
		ret = -ENODEV;
		goto err;
	}
	ret = cpufreq_register_driver(&zh960_cpufreq);
	if (ret)
		goto err;
	return 0;
err:
	if (infra)
		iounmap(infra);
	if (apmixed)
		iounmap(apmixed);
	return ret;
}

static void __exit zh960_cpufreq_exit(void)
{
	cpufreq_unregister_driver(&zh960_cpufreq);
	zh960_target_index(NULL, ARRAY_SIZE(zh960_freqs) - 2);	/* вернуть 1040 МГц */
	iounmap(infra);
	iounmap(apmixed);
}

module_init(zh960_cpufreq_init);
module_exit(zh960_cpufreq_exit);
MODULE_DESCRIPTION("MT6582 ARMPLL cpufreq (ZH960), без смены напряжения");
MODULE_LICENSE("GPL");
