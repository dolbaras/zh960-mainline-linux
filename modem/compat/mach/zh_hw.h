/* ZH960: регистры и прерывания модема MT6582 для драйвера CCCI из ядра 3.4 (заполняется в zh_glue.c) */
#ifndef __ZH_HW_H
#define __ZH_HW_H
#include <linux/types.h>
extern void __iomem *zh_infracfg, *zh_mcucfg, *zh_ccif_ap, *zh_ccif_md, *zh_debugtop, *zh_toprgu;
extern unsigned int zh_ccif_irq, zh_mdwdt_irq;
#define GIC_PRIVATE_SIGNALS	32
#define CCIF0_AP_IRQ_ID		zh_ccif_irq
#define MD_WDT_IRQ_ID		zh_mdwdt_irq
#define INFRACFG_AO_BASE	((unsigned long)zh_infracfg)
#define MCUSYS_CFGREG_BASE	((unsigned long)zh_mcucfg)
#define AP_CCIF_BASE		((unsigned long)zh_ccif_ap)
#define MD_CCIF_BASE		((unsigned long)zh_ccif_md)
#define DEBUGTOP_BASE		((unsigned long)zh_debugtop)
#define AP_RGU_BASE		((unsigned long)zh_toprgu)
#endif
