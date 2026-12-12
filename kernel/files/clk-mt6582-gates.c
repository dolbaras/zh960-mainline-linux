// SPDX-License-Identifier: GPL-2.0
/*
 * Затворы клоков MT6582: PERICFG (BTIF, AP_DMA, USB, UART, ...) и INFRACFG_AO (CONNMCU, PMICWRAP, ...).
 * Регистры SET/CLR/STA совпадают с downstream mt_clkmgr.c (PERI_PDN0 0x08/0x10/0x18, INFRA_PDN 0x40/0x44/0x48).
 * Источник частоты — заглушка из DT (fixed-clock): реальных PLL/мультиплексоров для MT6582 в mainline нет.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <dt-bindings/clock/mediatek,mt6582-clk.h>

#include "clk-gate.h"
#include "clk-mtk.h"

#define PARENT "dummy26m"

static const struct mtk_gate_regs peri_cg_regs = {
	.sta_ofs = 0x18, .clr_ofs = 0x10, .set_ofs = 0x08,
};

static const struct mtk_gate_regs infra_cg_regs = {
	.sta_ofs = 0x48, .clr_ofs = 0x44, .set_ofs = 0x40,
};

/* CLK_IGNORE_UNUSED: загрузчик оставил часть затворов открытыми (eMMC, USB, UART, ...), их драйверы ещё берут заглушки */
#define GATE_PERI(_id, _name, _shift) \
	GATE_MTK_FLAGS(_id, _name, PARENT, &peri_cg_regs, _shift, &mtk_clk_gate_ops_setclr, CLK_IGNORE_UNUSED)
#define GATE_INFRA(_id, _name, _shift) \
	GATE_MTK_FLAGS(_id, _name, PARENT, &infra_cg_regs, _shift, &mtk_clk_gate_ops_setclr, CLK_IGNORE_UNUSED)

static const struct mtk_gate peri_clks[] = {
	GATE_PERI(CLK_PERI_I2C3, "peri_i2c3", 0),
	GATE_PERI(CLK_PERI_I2C4, "peri_i2c4", 1),
	GATE_PERI(CLK_PERI_PWM1, "peri_pwm1", 2),
	GATE_PERI(CLK_PERI_PWM2, "peri_pwm2", 3),
	GATE_PERI(CLK_PERI_PWM3, "peri_pwm3", 4),
	GATE_PERI(CLK_PERI_PWM4, "peri_pwm4", 5),
	GATE_PERI(CLK_PERI_PWM5, "peri_pwm5", 6),
	GATE_PERI(CLK_PERI_PWM6, "peri_pwm6", 7),
	GATE_PERI(CLK_PERI_PWM7, "peri_pwm7", 8),
	GATE_PERI(CLK_PERI_PWM, "peri_pwm", 9),
	GATE_PERI(CLK_PERI_USB0, "peri_usb0", 10),
	GATE_PERI(CLK_PERI_AP_DMA, "peri_ap_dma", 11),
	GATE_PERI(CLK_PERI_MSDC30_0, "peri_msdc30_0", 12),
	GATE_PERI(CLK_PERI_MSDC30_1, "peri_msdc30_1", 13),
	GATE_PERI(CLK_PERI_MSDC30_2, "peri_msdc30_2", 14),
	GATE_PERI(CLK_PERI_NLI, "peri_nli", 15),
	GATE_PERI(CLK_PERI_UART0, "peri_uart0", 16),
	GATE_PERI(CLK_PERI_UART1, "peri_uart1", 17),
	GATE_PERI(CLK_PERI_UART2, "peri_uart2", 18),
	GATE_PERI(CLK_PERI_UART3, "peri_uart3", 19),
	GATE_PERI(CLK_PERI_BTIF, "peri_btif", 20),
	GATE_PERI(CLK_PERI_I2C0, "peri_i2c0", 21),
	GATE_PERI(CLK_PERI_I2C1, "peri_i2c1", 22),
	GATE_PERI(CLK_PERI_I2C2, "peri_i2c2", 23),
	GATE_PERI(CLK_PERI_AUXADC, "peri_auxadc", 24),
	GATE_PERI(CLK_PERI_SPI0, "peri_spi0", 25),
};

static const struct mtk_gate infra_clks[] = {
	GATE_INFRA(CLK_INFRA_DBGCLK, "infra_dbgclk", 0),
	GATE_INFRA(CLK_INFRA_SMI, "infra_smi", 1),
	GATE_INFRA(CLK_INFRA_AUDIO, "infra_audio", 5),
	GATE_INFRA(CLK_INFRA_EFUSE, "infra_efuse", 6),
	GATE_INFRA(CLK_INFRA_L2C_SRAM, "infra_l2c_sram", 7),
	GATE_INFRA(CLK_INFRA_M4U, "infra_m4u", 8),
	GATE_INFRA(CLK_INFRA_MD1MCUAXI, "infra_md1mcuaxi", 9),
	GATE_INFRA(CLK_INFRA_MD1HWMIXAXI, "infra_md1hwmixaxi", 10),
	GATE_INFRA(CLK_INFRA_MD1AHB, "infra_md1ahb", 11),
	GATE_INFRA(CLK_INFRA_CONNMCU, "infra_connmcu", 12),
	GATE_INFRA(CLK_INFRA_TRNG, "infra_trng", 13),
	GATE_INFRA(CLK_INFRA_CPUM, "infra_cpum", 15),
	GATE_INFRA(CLK_INFRA_KP, "infra_kp", 16),
	GATE_INFRA(CLK_INFRA_CCIF0, "infra_ccif0", 20),
	GATE_INFRA(CLK_INFRA_PMICWRAP, "infra_pmicwrap", 23),
};

static const struct mtk_clk_desc peri_desc = {
	.clks = peri_clks,
	.num_clks = ARRAY_SIZE(peri_clks),
};

static const struct mtk_clk_desc infra_desc = {
	.clks = infra_clks,
	.num_clks = ARRAY_SIZE(infra_clks),
};

static const struct of_device_id of_match_clk_mt6582[] = {
	{ .compatible = "mediatek,mt6582-pericfg", .data = &peri_desc },
	{ .compatible = "mediatek,mt6582-infracfg", .data = &infra_desc },
	{ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6582);

static struct platform_driver clk_mt6582_drv = {
	.probe = mtk_clk_simple_probe,
	.remove = mtk_clk_simple_remove,
	.driver = {
		.name = "clk-mt6582-gates",
		.of_match_table = of_match_clk_mt6582,
	},
};
module_platform_driver(clk_mt6582_drv);

MODULE_DESCRIPTION("MediaTek MT6582 PERICFG/INFRACFG clock gates");
MODULE_LICENSE("GPL");
