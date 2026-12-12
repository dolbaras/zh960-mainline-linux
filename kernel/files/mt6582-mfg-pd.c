// SPDX-License-Identifier: GPL-2.0
/*
 * Домен питания MFG (GPU Mali-400 MP2) MT6582 — минимальный genpd + затвор MFG_CG.
 * Последовательность — по downstream spm_mtcmos_ctrl_mfg (mt_spm_mtcmos.c): SPM_MFG_PWR_CON 0x214,
 * статус PWR_STATUS(_S) 0x60c/0x610 бит 4, SRAM ACK бит 12; защита шины TOPAXI для MFG в штатном ядре отключена.
 * Мультиплексор MFG (CLK_CFG_1 TOPCKGEN) и MMPLL оставлены загрузчиком включёнными. После подачи питания открываем
 * затвор G3D_CONFIG (MFG_CG_CLR = +8, бит 0).
 */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>

#define SPM_POWERON_CONFIG_EN	0x000
#define SPM_PROJECT_CODE_KEY	(0x0b16 << 16)
#define SPM_MFG_PWR_CON		0x214
#define SPM_PWR_STATUS		0x60c
#define SPM_PWR_STATUS_S	0x610

#define PWR_RST_B		BIT(0)
#define PWR_ISO			BIT(1)
#define PWR_ON			BIT(2)
#define PWR_ON_S		BIT(3)
#define PWR_CLK_DIS		BIT(4)
#define SRAM_PDN		BIT(8)
#define MFG_SRAM_ACK		BIT(12)
#define MFG_PWR_STA		BIT(4)

#define MFG_CG_CON		0x0
#define MFG_CG_SET		0x4
#define MFG_CG_CLR		0x8

struct mt6582_mfg_pd {
	struct generic_pm_domain genpd;
	void __iomem *spm;
	void __iomem *cfg;
};

#define to_pd(d) container_of(d, struct mt6582_mfg_pd, genpd)

static void spm_rmw(struct mt6582_mfg_pd *pd, u32 clr, u32 set)
{
	u32 v = readl(pd->spm + SPM_MFG_PWR_CON);

	writel((v & ~clr) | set, pd->spm + SPM_MFG_PWR_CON);
}

static int wait_status(struct mt6582_mfg_pd *pd, bool on)
{
	int i;

	for (i = 0; i < 2000; i++) {
		bool a = readl(pd->spm + SPM_PWR_STATUS) & MFG_PWR_STA;
		bool b = readl(pd->spm + SPM_PWR_STATUS_S) & MFG_PWR_STA;

		if (on ? (a && b) : (!a && !b))
			return 0;
		usleep_range(10, 20);
	}
	return -ETIMEDOUT;
}

static int mfg_pd_on(struct generic_pm_domain *gpd)
{
	struct mt6582_mfg_pd *pd = to_pd(gpd);
	int i, ret;

	spm_rmw(pd, 0, PWR_ON);
	spm_rmw(pd, 0, PWR_ON_S);
	ret = wait_status(pd, true);
	if (ret)
		return ret;

	spm_rmw(pd, PWR_CLK_DIS, 0);
	spm_rmw(pd, PWR_ISO, 0);
	spm_rmw(pd, 0, PWR_RST_B);
	spm_rmw(pd, SRAM_PDN, 0);
	for (i = 0; i < 1000 && (readl(pd->spm + SPM_MFG_PWR_CON) & MFG_SRAM_ACK); i++)
		udelay(5);

	writel(BIT(0), pd->cfg + MFG_CG_CLR);	/* открыть затвор G3D */
	return 0;
}

static int mfg_pd_off(struct generic_pm_domain *gpd)
{
	struct mt6582_mfg_pd *pd = to_pd(gpd);
	int i;

	writel(BIT(0), pd->cfg + MFG_CG_SET);
	spm_rmw(pd, 0, SRAM_PDN);
	for (i = 0; i < 1000 && !(readl(pd->spm + SPM_MFG_PWR_CON) & MFG_SRAM_ACK); i++)
		udelay(5);
	spm_rmw(pd, 0, PWR_ISO);
	spm_rmw(pd, PWR_RST_B, PWR_CLK_DIS);
	spm_rmw(pd, PWR_ON | PWR_ON_S, 0);
	return wait_status(pd, false);
}

static int mt6582_mfg_pd_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct mt6582_mfg_pd *pd;
	bool is_on;
	int ret;

	pd = devm_kzalloc(dev, sizeof(*pd), GFP_KERNEL);
	if (!pd)
		return -ENOMEM;

	/* SPM делит окно с conn-pd, поэтому of_iomap (без резервирования региона) */
	pd->cfg = of_iomap(np, 0);
	pd->spm = of_iomap(np, 1);
	if (!pd->spm || !pd->cfg)
		return -ENOMEM;

	writel(SPM_PROJECT_CODE_KEY | BIT(0), pd->spm + SPM_POWERON_CONFIG_EN);

	is_on = (readl(pd->spm + SPM_PWR_STATUS) & MFG_PWR_STA) &&
		(readl(pd->spm + SPM_PWR_STATUS_S) & MFG_PWR_STA);

	pd->genpd.name = "mfg";
	pd->genpd.power_on = mfg_pd_on;
	pd->genpd.power_off = mfg_pd_off;
	ret = pm_genpd_init(&pd->genpd, NULL, !is_on);
	if (ret)
		return ret;
	ret = of_genpd_add_provider_simple(np, &pd->genpd);
	if (ret)
		pm_genpd_remove(&pd->genpd);
	dev_info(dev, "MFG power domain registered (initially %s)\n", is_on ? "on" : "off");
	return ret;
}

static const struct of_device_id mt6582_mfg_pd_of[] = {
	{ .compatible = "mediatek,mt6582-mfg-pd" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6582_mfg_pd_of);

static struct platform_driver mt6582_mfg_pd_drv = {
	.probe = mt6582_mfg_pd_probe,
	.driver = {
		.name = "mt6582-mfg-pd",
		.of_match_table = mt6582_mfg_pd_of,
	},
};
builtin_platform_driver(mt6582_mfg_pd_drv);

MODULE_DESCRIPTION("MediaTek MT6582 MFG (Mali-400) power domain");
MODULE_LICENSE("GPL");
