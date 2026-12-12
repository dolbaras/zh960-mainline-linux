/* Bare-metal: ищет в ОЗУ [SCAN_START, SCAN_END) слово-паттерн PAT (по границе 4 байта). Кормит WDT.
 * r11 = адрес первого вхождения, sp = адрес последнего, pc.d = число вхождений (макс. 0x3ffffff). 0 = не найдено. */
typedef unsigned int u32;
#define R(a) (*(volatile u32 *)(a))
static void report(u32 a, u32 b, u32 d)
{
	u32 pcaddr = 0xA0000000u | ((d << 2) & 0x1ffffffcu);
	R(pcaddr) = 0xeafffffe;
	asm volatile("dsb\n isb\n mov r11, %0\n mov sp, %1\n bx %2\n" :: "r"(a), "r"(b), "r"(pcaddr) : "memory");
	for (;;) ;
}
void main(void)
{
	u32 first = 0, last = 0, n = 0;
	for (u32 a = SCAN_START; a < SCAN_END; a += 4) {
		if (R(a) == PAT) { if (!n) first = a; last = a; n++; }
		if (!(a & 0xfffff)) R(0x10007008) = 0x1971;      /* кормить WDT каждый МБ */
	}
	report(first, last, n);
}
