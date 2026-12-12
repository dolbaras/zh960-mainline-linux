// SPDX-License-Identifier: GPL-2.0
/*
 * Минимальный pinmux для MT6582 (ZH960): режимы пинов из DT до пробы периферии.
 * Узел: compatible = "jlinksz,zh960-pinmux"; reg = <0x10005000 0x1000>;
 *       jlinksz,pins = <пин режим пин режим ...>;
 * Регистры режима: 0x600 + (пин/5)*0x10, 3 бита на пин (5 пинов на регистр).
 */
#include <linux/init.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/printk.h>

static int __init zh960_pinmux_init(void)
{
	struct device_node *np;
	void __iomem *base;
	u32 pin, mode;
	int i, n;

	for_each_compatible_node(np, NULL, "jlinksz,zh960-pinmux") {
		base = of_iomap(np, 0);
		if (!base)
			continue;
		n = of_property_count_u32_elems(np, "jlinksz,pins");
		for (i = 0; i + 1 < n; i += 2) {
			u32 reg, sh, v;

			of_property_read_u32_index(np, "jlinksz,pins", i, &pin);
			of_property_read_u32_index(np, "jlinksz,pins", i + 1, &mode);
			reg = 0x600 + (pin / 5) * 0x10;
			sh = (pin % 5) * 3;
			v = readl(base + reg);
			v = (v & ~(7u << sh)) | ((mode & 7u) << sh);
			writel(v, base + reg);
			pr_debug("zh960-pinmux: pin %u -> mode %u\n", pin, mode);
		}
		pr_info("zh960-pinmux: %d выводов настроено\n", n / 2);
		iounmap(base);
	}
	return 0;
}
postcore_initcall(zh960_pinmux_init);
