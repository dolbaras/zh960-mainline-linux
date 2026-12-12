// SPDX-License-Identifier: GPL-2.0
/*
 * Домен питания CONN (WiFi/BT/GPS/FM, CONSYS) MT6582 — минимальный genpd.
 * Последовательность — по downstream spm_mtcmos_ctrl_connsys (mt_spm_mtcmos.c, ubports/kernel_vegetahd):
 *   вкл:  PWR_ON, PWR_ON_S, ждать PWR_STATUS(_S)[1], снять CLK_DIS и ISO, поднять RST_B,
 *         снять SRAM_PDN, снять защиту шины TOPAXI_PROT_EN (маска 0x0104), ждать STA1.
 *   выкл: защита шины, SRAM_PDN, ISO, RST_B=0 + CLK_DIS, снять PWR_ON/PWR_ON_S, ждать.
 * Регистры: SPM 0x10006000 (+0x280 CONN_PWR_CON, +0x60c/0x610 PWR_STATUS/_S), INFRACFG_AO 0x10001000 (+0x220/0x228).
 */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/regmap.h>

#define SPM_POWERON_CONFIG_EN	0x000
#define SPM_PROJECT_CODE_KEY	(0x0b16 << 16)
#define SPM_CONN_PWR_CON	0x280
#define SPM_PWR_STATUS		0x60c
#define SPM_PWR_STATUS_S	0x610

#define PWR_RST_B		BIT(0)
#define PWR_ISO			BIT(1)
#define PWR_ON			BIT(2)
#define PWR_ON_S		BIT(3)
#define PWR_CLK_DIS		BIT(4)
#define SRAM_PDN		BIT(8)

#define CONN_PWR_STA		BIT(1)

#define TOPAXI_PROT_EN		0x220
#define TOPAXI_PROT_STA1	0x228
#define CONN_PROT_MASK		0x0104

struct mt6582_conn_pd {
	struct generic_pm_domain genpd;
	void __iomem *spm;
	struct regmap *infra;
};

#define to_pd(d) container_of(d, struct mt6582_conn_pd, genpd)

static inline void spm_rmw(struct mt6582_conn_pd *pd, u32 off, u32 clr, u32 set)
{
	u32 v = readl(pd->spm + off);

	writel((v & ~clr) | set, pd->spm + off);
}

static int conn_wait_status(struct mt6582_conn_pd *pd, bool on)
{
	int i;

	for (i = 0; i < 2000; i++) {
		bool a = readl(pd->spm + SPM_PWR_STATUS) & CONN_PWR_STA;
		bool b = readl(pd->spm + SPM_PWR_STATUS_S) & CONN_PWR_STA;

		if (on ? (a && b) : (!a && !b))
			return 0;
		usleep_range(10, 20);
	}
	return -ETIMEDOUT;
}

static int conn_prot_wait(struct mt6582_conn_pd *pd, bool enabled)
{
	u32 v;
	int i;

	for (i = 0; i < 1000; i++) {
		regmap_read(pd->infra, TOPAXI_PROT_STA1, &v);
		v &= CONN_PROT_MASK;
		if (enabled ? v == CONN_PROT_MASK : v == 0)
			return 0;
		udelay(5);
	}
	return -ETIMEDOUT;
}

static int conn_pd_on(struct generic_pm_domain *gpd)
{
	struct mt6582_conn_pd *pd = to_pd(gpd);
	int ret;

	spm_rmw(pd, SPM_CONN_PWR_CON, 0, PWR_ON);
	spm_rmw(pd, SPM_CONN_PWR_CON, 0, PWR_ON_S);
	ret = conn_wait_status(pd, true);
	if (ret)
		return ret;

	spm_rmw(pd, SPM_CONN_PWR_CON, PWR_CLK_DIS, 0);
	spm_rmw(pd, SPM_CONN_PWR_CON, PWR_ISO, 0);
	spm_rmw(pd, SPM_CONN_PWR_CON, 0, PWR_RST_B);
	spm_rmw(pd, SPM_CONN_PWR_CON, SRAM_PDN, 0);

	regmap_update_bits(pd->infra, TOPAXI_PROT_EN, CONN_PROT_MASK, 0);
	return conn_prot_wait(pd, false);
}

static int conn_pd_off(struct generic_pm_domain *gpd)
{
	struct mt6582_conn_pd *pd = to_pd(gpd);

	regmap_update_bits(pd->infra, TOPAXI_PROT_EN, CONN_PROT_MASK, CONN_PROT_MASK);
	conn_prot_wait(pd, true);

	spm_rmw(pd, SPM_CONN_PWR_CON, 0, SRAM_PDN);
	spm_rmw(pd, SPM_CONN_PWR_CON, 0, PWR_ISO);
	spm_rmw(pd, SPM_CONN_PWR_CON, PWR_RST_B, PWR_CLK_DIS);
	spm_rmw(pd, SPM_CONN_PWR_CON, PWR_ON | PWR_ON_S, 0);
	return conn_wait_status(pd, false);
}

static int mt6582_conn_pd_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mt6582_conn_pd *pd;
	bool is_on;
	int ret;

	pd = devm_kzalloc(dev, sizeof(*pd), GFP_KERNEL);
	if (!pd)
		return -ENOMEM;

	pd->spm = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(pd->spm))
		return PTR_ERR(pd->spm);

	pd->infra = syscon_regmap_lookup_by_phandle(dev->of_node, "mediatek,infracfg");
	if (IS_ERR(pd->infra))
		return PTR_ERR(pd->infra);

	/* ключ разрешения записи в конфигурацию питания SPM (как в штатном ядре) */
	writel(SPM_PROJECT_CODE_KEY | BIT(0), pd->spm + SPM_POWERON_CONFIG_EN);

	is_on = (readl(pd->spm + SPM_PWR_STATUS) & CONN_PWR_STA) &&
		(readl(pd->spm + SPM_PWR_STATUS_S) & CONN_PWR_STA);

	pd->genpd.name = "conn";
	pd->genpd.power_on = conn_pd_on;
	pd->genpd.power_off = conn_pd_off;
	ret = pm_genpd_init(&pd->genpd, NULL, !is_on);
	if (ret)
		return ret;

	ret = of_genpd_add_provider_simple(dev->of_node, &pd->genpd);
	if (ret)
		pm_genpd_remove(&pd->genpd);
	dev_info(dev, "CONN power domain registered (initially %s)\n", is_on ? "on" : "off");
	return ret;
}

static const struct of_device_id mt6582_conn_pd_of[] = {
	{ .compatible = "mediatek,mt6582-conn-pd" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6582_conn_pd_of);

static struct platform_driver mt6582_conn_pd_drv = {
	.probe = mt6582_conn_pd_probe,
	.driver = {
		.name = "mt6582-conn-pd",
		.of_match_table = mt6582_conn_pd_of,
	},
};
builtin_platform_driver(mt6582_conn_pd_drv);

MODULE_DESCRIPTION("MediaTek MT6582 CONN (CONSYS) power domain");
MODULE_LICENSE("GPL");
