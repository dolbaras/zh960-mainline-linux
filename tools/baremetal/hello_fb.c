/* Bare-metal тест вместо ядра: LK прыгает сюда (ARM, MMU/кэши выключены, r0=0 r1=machtype r2=atags).
 * Заливает семь возможных буферов региона mtkfb (0xbe300000..) разными цветами и ~60 с кормит watchdog,
 * затем перестаёт -> сброс -> Android. Цвет на экране показывает, какой буфер сканируется. */
typedef unsigned int u32;
#define FB_BASE  0xbc000000u   /* вся верхняя 64 МБ ОЗУ, буферы подряд */
#define FB_BYTES (800u * 1280u * 4u)          /* 4 096 000 */
#define WDT_RESTART (*(volatile u32 *)0x10007008)
#define GPT_CNT     (*(volatile u32 *)0x10008048)   /* GPT4 free-run 13 МГц (предположение) */

/* БЕЗ белого: красный, зелёный, синий, жёлтый, голубой, фиолетовый, оранжевый, серый; дальше по кругу с чёрным */
static const u32 col[16] = {0xffff0000,0xff00ff00,0xff0000ff,0xffffff00,0xff00ffff,0xffff00ff,0xffff8000,0xff808080,
			    0xff000000,0xff800000,0xff008000,0xff000080,0xff808000,0xff008080,0xff800080,0xff404040};

static void fill(u32 base, u32 c)
{
	volatile u32 *p = (volatile u32 *)base;
	for (u32 i = 0; i < FB_BYTES / 4; i++) p[i] = c;
}

void main(void)
{
	for (int k = 0; k < 16; k++) {
		u32 base = FB_BASE + (u32)k * FB_BYTES;
		if (base + FB_BYTES > 0xc0000000u) break;
		fill(base, col[k]);
	}
	/* ~60 с: по таймеру, если тикает; иначе по счётчику */
	u32 t0 = GPT_CNT, spin = 0;
	for (volatile int i = 0; i < 200000; i++) ;
	int timer_ok = (GPT_CNT != t0);
	t0 = GPT_CNT;
	for (;;) {
		WDT_RESTART = 0x1971;
		for (volatile int i = 0; i < 200000; i++) ;
		if (timer_ok) { if ((GPT_CNT - t0) > 13000000u * 60u) break; }
		else if (++spin > 3000) break;
	}
	for (;;) ;           /* больше не кормим */
}
