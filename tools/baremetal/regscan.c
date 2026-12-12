/* Bare-metal зонд регистров без дисплея. Результат отдаётся через регистры CPU, которые LK/AEE сохраняет при сбросе по WDT:
 * читается потом из `adb shell cat /proc/aed/reboot-reason` (CORE_0 PC / FP=r11 / SP).
 * Режим SCAN (-DSCAN_START=.. -DSCAN_END=..): ищет слова в [0xbc000000,0xc0000000) в окне регистров;
 *     r11 = hit0|hit1<<16, sp = hit2|hit3<<16, pc = 0x90000000+hit4*4 (hit = (адрес-SCAN_START)/4, 0xffff = нет).
 * Режим READ (-DREAD0=.. -DREAD1=.. -DREAD2=..): r11 = *READ0, sp = *READ1, pc = 0xA0000000 | (*READ2 & 0x1ffffffc). */
typedef unsigned int u32;
#define R(a) (*(volatile u32 *)(a))

static void report(u32 a, u32 b, u32 pcaddr)
{
	R(pcaddr) = 0xeafffffe;          /* b . */
	asm volatile("dsb\n isb\n mov r11, %0\n mov sp, %1\n bx %2\n" :: "r"(a), "r"(b), "r"(pcaddr) : "memory");
	for (;;) ;
}

void main(void)
{
#ifdef SCAN_START
	u32 hit[6] = {0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff}; int n = 0;
	for (u32 a = SCAN_START; a < SCAN_END && n < 5; a += 4) {
		u32 v = R(a);
		if (v >= 0xbc000000u && v < 0xc0000000u) hit[n++] = (a - SCAN_START) / 4;
	}
	report(hit[0] | (hit[1] << 16), hit[2] | (hit[3] << 16), 0x90000000u + hit[4] * 4);
#else
	u32 v0 = R(READ0), v1 = R(READ1), v2 = R(READ2);
	report(v0, v1, 0xA0000000u | (v2 & 0x1ffffffcu));
#endif
}
