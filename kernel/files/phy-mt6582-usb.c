// SPDX-License-Identifier: GPL-2.0
/*
 * Минимальный USB2-PHY MT6582 (устройство-режим). Последовательность — по
 * u-boot drivers/usb/musb-new/mt85xx.c (то же семейство PHY, что у MT6589/MT8127).
 * Включает затвор тактирования USB в PERICFG (PDN0 бит 10) и по возможности пишет
 * диагностику в dmesg (журнал уходит в expdb).
 */
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>

#define PERI_PDN_CLR0	0x10
#define PERI_PDN_STA0	0x18
#define PERI_USB_BIT	BIT(10)

struct mt6582_usb_phy {
	struct device *dev;
	void __iomem *phy;	/* 0x11210800 */
	void __iomem *peri;	/* 0x10003000 */
};

#define R8(p, o)	readb((p)->phy + (o))
#define W8(p, o, v)	writeb((v), (p)->phy + (o))
#define SET8(p, o, m)	W8(p, o, R8(p, o) | (m))
#define CLR8(p, o, m)	W8(p, o, R8(p, o) & ~(m))

static void dump_regs(struct mt6582_usb_phy *p, const char *tag)
{
	dev_info(p->dev, "%s: PERI_STA0=%08x phy[00]=%02x [18]=%02x [1a]=%02x [1d]=%02x [20]=%02x [21]=%02x [22]=%02x [68]=%02x [69]=%02x [6a]=%02x [6b]=%02x [6c]=%02x [6d]=%02x [6e]=%02x\n",
		 tag, readl(p->peri + PERI_PDN_STA0),
		 R8(p, 0x00), R8(p, 0x18), R8(p, 0x1a), R8(p, 0x1d), R8(p, 0x20),
		 R8(p, 0x21), R8(p, 0x22), R8(p, 0x68), R8(p, 0x69), R8(p, 0x6a),
		 R8(p, 0x6b), R8(p, 0x6c), R8(p, 0x6d), R8(p, 0x6e));
}

static int mt6582_usb_phy_power_on(struct phy *phy)
{
	struct mt6582_usb_phy *p = phy_get_drvdata(phy);

	dev_info(p->dev, "power_on: PERI_STA0 до включения затвора = %08x\n", readl(p->peri + PERI_PDN_STA0));
	writel(PERI_USB_BIT, p->peri + PERI_PDN_CLR0);
	usleep_range(100, 200);
	dev_info(p->dev, "power_on: PERI_STA0 после = %08x\n", readl(p->peri + PERI_PDN_STA0));

	dump_regs(p, "до");

	/* mt_usb_phy_recover() */
	CLR8(p, 0x1d, 0x10);		/* PUPD_BIST_EN = 0 */
	CLR8(p, 0x6b, 0x04);		/* force_uart_en = 0 */
	CLR8(p, 0x6e, 0x01);		/* RG_UART_EN = 0 */
	CLR8(p, 0x6a, 0x04);
	CLR8(p, 0x21, 0x03);
	CLR8(p, 0x68, 0xf4);
	CLR8(p, 0x69, 0x3c);
	CLR8(p, 0x6a, 0xba);
	CLR8(p, 0x1a, 0x80);		/* BC11_SW_EN = 0 */
	SET8(p, 0x1a, 0x10);		/* OTG_VBUSSCMP_EN = 1 */
	CLR8(p, 0x18, 0x08);
	SET8(p, 0x18, 0x06);
	msleep(2);
	/* mt_usb_phy_poweron(): OTG enable, release force suspendm, принудительно device */
	SET8(p, 0x22, 0x04);
	CLR8(p, 0x22, 0x03);
	SET8(p, 0x20, 0x10);
	CLR8(p, 0x6a, 0x04);
	msleep(2);
	CLR8(p, 0x6c, 0x10);
	SET8(p, 0x6c, 0x2e);
	SET8(p, 0x6d, 0x3e);
	SET8(p, 0x00, 0x20);		/* VRT internal R */
	msleep(2);

	dump_regs(p, "после");
	return 0;
}

static int mt6582_usb_phy_power_off(struct phy *phy)
{
	struct mt6582_usb_phy *p = phy_get_drvdata(phy);

	SET8(p, 0x68, 0xc4);
	CLR8(p, 0x68, 0x30);
	SET8(p, 0x68, 0x10);
	SET8(p, 0x6a, 0xba);
	return 0;
}

/* Роль: принудительный IDDIG в U2PHYDTM1 (0x6c/0x6d), как в mtk-tphy: 0x6d.1 = FORCE_IDDIG, 0x6c.1 = RG_IDDIG (0 = хост).
 * Именно эти регистры стоковое ядро трогает в mt_usb_*(«let PHY resample VBUS, 0x6d/0x6c»). Питание VBUS (GPIO12) — драйвер zh960-otg. */
static int mt6582_usb_phy_set_mode(struct phy *phy, enum phy_mode mode, int submode)
{
	struct mt6582_usb_phy *p = phy_get_drvdata(phy);

	switch (mode) {
	case PHY_MODE_USB_HOST:
		SET8(p, 0x6d, 0x02);
		CLR8(p, 0x6c, 0x02);
		break;
	case PHY_MODE_USB_DEVICE:
		SET8(p, 0x6d, 0x02);
		SET8(p, 0x6c, 0x02);
		break;
	case PHY_MODE_USB_OTG:
		CLR8(p, 0x6d, 0x02);
		break;
	default:
		return -EINVAL;
	}
	dev_info(p->dev, "режим %d: 0x6c=%02x 0x6d=%02x\n", mode, R8(p, 0x6c), R8(p, 0x6d));
	return 0;
}

static const struct phy_ops mt6582_usb_phy_ops = {
	.power_on = mt6582_usb_phy_power_on,
	.power_off = mt6582_usb_phy_power_off,
	.set_mode = mt6582_usb_phy_set_mode,
	.owner = THIS_MODULE,
};

static int mt6582_usb_phy_probe(struct platform_device *pdev)
{
	struct mt6582_usb_phy *p;
	struct phy *phy;
	struct phy_provider *prov;

	p = devm_kzalloc(&pdev->dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = &pdev->dev;
	p->phy = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(p->phy))
		return PTR_ERR(p->phy);
	p->peri = devm_platform_ioremap_resource(pdev, 1);
	if (IS_ERR(p->peri))
		return PTR_ERR(p->peri);
	phy = devm_phy_create(&pdev->dev, NULL, &mt6582_usb_phy_ops);
	if (IS_ERR(phy))
		return PTR_ERR(phy);
	phy_set_drvdata(phy, p);
	prov = devm_of_phy_provider_register(&pdev->dev, of_phy_simple_xlate);
	return PTR_ERR_OR_ZERO(prov);
}

static const struct of_device_id mt6582_usb_phy_of[] = {
	{ .compatible = "mediatek,mt6582-usb-phy" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6582_usb_phy_of);

static struct platform_driver mt6582_usb_phy_driver = {
	.probe = mt6582_usb_phy_probe,
	.driver = { .name = "mt6582-usb-phy", .of_match_table = mt6582_usb_phy_of },
};
module_platform_driver(mt6582_usb_phy_driver);
MODULE_DESCRIPTION("MediaTek MT6582 USB2 PHY (device/host)");
MODULE_LICENSE("GPL");
