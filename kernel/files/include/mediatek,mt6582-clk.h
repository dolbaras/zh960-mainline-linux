/* SPDX-License-Identifier: GPL-2.0 */
/* Затворы клоков PERICFG / INFRACFG_AO MT6582 (номера = номер бита в регистре PDN) */
#ifndef _DT_BINDINGS_CLK_MT6582_H
#define _DT_BINDINGS_CLK_MT6582_H

/* PERICFG (PERI_PDN0) */
#define CLK_PERI_I2C3		0
#define CLK_PERI_I2C4		1
#define CLK_PERI_PWM1		2
#define CLK_PERI_PWM2		3
#define CLK_PERI_PWM3		4
#define CLK_PERI_PWM4		5
#define CLK_PERI_PWM5		6
#define CLK_PERI_PWM6		7
#define CLK_PERI_PWM7		8
#define CLK_PERI_PWM		9
#define CLK_PERI_USB0		10
#define CLK_PERI_AP_DMA		11
#define CLK_PERI_MSDC30_0	12
#define CLK_PERI_MSDC30_1	13
#define CLK_PERI_MSDC30_2	14
#define CLK_PERI_NLI		15
#define CLK_PERI_UART0		16
#define CLK_PERI_UART1		17
#define CLK_PERI_UART2		18
#define CLK_PERI_UART3		19
#define CLK_PERI_BTIF		20
#define CLK_PERI_I2C0		21
#define CLK_PERI_I2C1		22
#define CLK_PERI_I2C2		23
#define CLK_PERI_AUXADC		24
#define CLK_PERI_SPI0		25
#define CLK_PERI_NR		26

/* INFRACFG_AO (INFRA_PDN); номер = порядковый индекс (бит в скобках) */
#define CLK_INFRA_DBGCLK	0	/* бит 0 */
#define CLK_INFRA_SMI		1	/* бит 1 */
#define CLK_INFRA_AUDIO		2	/* бит 5 */
#define CLK_INFRA_EFUSE		3	/* бит 6 */
#define CLK_INFRA_L2C_SRAM	4	/* бит 7 */
#define CLK_INFRA_M4U		5	/* бит 8 */
#define CLK_INFRA_MD1MCUAXI	6	/* бит 9 */
#define CLK_INFRA_MD1HWMIXAXI	7	/* бит 10 */
#define CLK_INFRA_MD1AHB	8	/* бит 11 */
#define CLK_INFRA_CONNMCU	9	/* бит 12 */
#define CLK_INFRA_TRNG		10	/* бит 13 */
#define CLK_INFRA_CPUM		11	/* бит 15 */
#define CLK_INFRA_KP		12	/* бит 16 */
#define CLK_INFRA_CCIF0		13	/* бит 20 */
#define CLK_INFRA_PMICWRAP	14	/* бит 23 */
#define CLK_INFRA_NR		15

#endif
