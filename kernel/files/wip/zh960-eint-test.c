// SPDX-License-Identifier: GPL-2.0
/*
 * Проверка контроллера внешних прерываний EINT MT6582 (0x1000B000, GIC SPI 113 через mediatek,mt6577-sysirq).
 * Только тест: программно поднимает EINT (EINT_SOFT_SET) и смотрит, дошло ли прерывание до обработчика.
 * Регистры — из стокового mach/eint.h: STA 0x000, INTACK 0x040, MASK 0x080 (+0x40 SET, +0x80 CLR), SENS 0x140 (1 = уровень),
 * SOFT 0x200, POL 0x300 (1 = высокий), D0_EN 0x400. Линия PMIC MT6323 в стоке — EINT 25, уровень, высокий.
 * Параметры: chan (канал, по умолчанию 25), type (тип линии GIC: 4 = LEVEL_HIGH, 8 = LEVEL_LOW), soft (1 = программный запуск).
 * Защита от шторма: после 50 прерываний линия выключается.
 */
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/delay.h>

#define EINT_BASE	0x1000b000
#define STA		0x000
#define INTACK		0x040
#define MASK		0x080
#define MASK_SET	0x0c0
#define MASK_CLR	0x100
#define SENS		0x140
#define SENS_SET	0x180
#define SOFT		0x200
#define SOFT_SET	0x240
#define SOFT_CLR	0x280
#define POL		0x300
#define POL_SET		0x340
#define D0_EN		0x400

static unsigned int chan = 25;
module_param(chan, uint, 0444);
static unsigned int type = IRQ_TYPE_LEVEL_HIGH;
module_param(type, uint, 0444);
static unsigned int soft = 1;
module_param(soft, uint, 0444);

static void __iomem *eint;
static int virq;
static atomic_t hits = ATOMIC_INIT(0);
static u32 last_sta;

#define RB(off)	(eint + (off) + 4 * (chan / 32))
#define BIT_C	BIT(chan % 32)

static irqreturn_t eint_isr(int irq, void *d)
{
	u32 sta = readl(RB(STA));

	last_sta = sta;
	writel(BIT_C, RB(MASK_SET));
	writel(BIT_C, RB(SOFT_CLR));
	writel(BIT_C, RB(INTACK));
	if (atomic_inc_return(&hits) >= 50) {
		disable_irq_nosync(irq);
		return IRQ_HANDLED;
	}
	return IRQ_HANDLED;
}

static void dump(const char *what)
{
	pr_info("zh960-eint: %s: STA=%08x MASK=%08x SENS=%08x POL=%08x D0_EN=%08x SOFT=%08x (бит %u) hits=%d\n", what,
		readl(RB(STA)), readl(RB(MASK)), readl(RB(SENS)), readl(RB(POL)), readl(RB(D0_EN)), readl(RB(SOFT)),
		chan % 32, atomic_read(&hits));
}

static int __init t_init(void)
{
	struct of_phandle_args a = { .args_count = 3, .args = { 0 /* GIC_SPI */, 113, type } };
	int ret;

	a.np = of_find_compatible_node(NULL, NULL, "mediatek,mt6577-sysirq");
	if (!a.np)
		return -ENODEV;
	virq = irq_create_of_mapping(&a);
	of_node_put(a.np);
	if (!virq)
		return -EINVAL;
	eint = ioremap(EINT_BASE, 0x1000);
	if (!eint)
		return -ENOMEM;
	dump("исходно");
	writel(BIT_C, RB(MASK_SET));		/* пока настраиваем — замаскирован */
	writel(BIT_C, RB(INTACK));
	ret = request_irq(virq, eint_isr, 0, "zh960-eint-test", NULL);
	if (ret) {
		iounmap(eint);
		return ret;
	}
	mdelay(5);
	pr_info("zh960-eint: после request_irq hits=%d (если > 0 при замаскированном канале — неверная полярность GIC)\n",
		atomic_read(&hits));
	if (soft && atomic_read(&hits) == 0) {
		writel(readl(RB(D0_EN)) | BIT_C, RB(D0_EN));	/* канал — домену AP */
		writel(BIT_C, RB(MASK_CLR));
		writel(BIT_C, RB(SOFT_SET));
		mdelay(5);
		dump("после SOFT_SET");
		pr_info("zh960-eint: программный запуск: hits=%d last_sta=%08x\n", atomic_read(&hits), last_sta);
		writel(BIT_C, RB(SOFT_CLR));
		writel(BIT_C, RB(MASK_SET));
	}
	return 0;
}

static void __exit t_exit(void)
{
	writel(BIT_C, RB(MASK_SET));
	writel(BIT_C, RB(SOFT_CLR));
	free_irq(virq, NULL);
	irq_dispose_mapping(virq);
	dump("выгрузка");
	iounmap(eint);
}

module_init(t_init);
module_exit(t_exit);
MODULE_DESCRIPTION("MT6582 EINT test (ZH960)");
MODULE_LICENSE("GPL");
