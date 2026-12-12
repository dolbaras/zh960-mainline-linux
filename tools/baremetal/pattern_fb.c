/* Bare-metal: рисует асимметричную тестовую картинку в кадровый буфер, который сканирует дисплей (найден тестом hello_fb: 0xbcbb8000),
 * держит ~60 с (кормит WDT), затем перестаёт -> сброс -> Android.
 * ФОРМАТ ДИСПЛЕЯ (узнан по регистрам OVL 0x14007080/84/9c): RGB565, pitch 1600 байт, 800x1280, адрес 0xbe300000 (+ второй буфер 0xbe4f4000).
 * Картинка: полосы сверху вниз (красная, зелёная, синяя, голубая), белый квадрат 100x100 сверху слева, чёрный сверху справа. */
typedef unsigned int u32;
#define FB_ADDR   0xbe300000u
#define FB_ADDR2  0xbe4f4000u
#define W 800u
#define H 1280u
#define STRIDE_PX 800u        /* pitch 1600 байт, 16 бит/пиксель */
typedef unsigned short u16;
#define WDT_RESTART (*(volatile u32 *)0x10007008)
#define GPT_CNT     (*(volatile u32 *)0x10008048)

void main(void)
{
	volatile u16 *fb = (volatile u16 *)FB_ADDR, *fb2 = (volatile u16 *)FB_ADDR2;
	static const u16 band[4] = {0xf800, 0x07e0, 0x001f, 0x07ff};   /* красный, зелёный, синий, голубой */
	for (u32 y = 0; y < H; y++)
		for (u32 x = 0; x < W; x++) {
			u16 c = band[y / (H / 4)];
			if (y < 100 && x < 100) c = 0xffff;
			else if (y < 100 && x >= W - 100) c = 0x0000;
			fb[y * STRIDE_PX + x] = c;
			fb2[y * STRIDE_PX + x] = c;
		}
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
	for (;;) ;
}
