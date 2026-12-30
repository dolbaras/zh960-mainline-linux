/* ZH960: отличия API ядра 3.4 -> 7.4, общие для всех файлов (подключается через -include) */
#ifndef __ZH_COMPAT_H
#define __ZH_COMPAT_H
#include <linux/version.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/timer.h>
#include <linux/bug.h>
#include <linux/hardirq.h>
#define del_timer(t)		timer_delete(t)
#define del_timer_sync(t)	timer_delete_sync(t)
#define in_irq()		in_hardirq()
#define ASSERT(x)		WARN_ON(!(x))
/* память модема — не в линейном отображении; некэшируемая обычная память допускает невыровненный доступ */
#define ioremap_nocache(a, s)	ioremap_wc((a), (s))
/*
 * Стоковое ядро берёт это из бита 6 регистра RTC_SPAR0 (MT6323, 0x8030). На ZH960 он 0, и сток
 * сообщает модему MISC_32K_LESS = SUPPORT (support_mask 0xa, а не 0x6).
 */
static inline int crystal_exist_status(void) { return 0; }
#endif
