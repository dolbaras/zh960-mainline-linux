/* Bare-metal зонд GIC + arch timer (MT6582, GIC-400 @0x10211000/0x10212000). Результат — через PC/FP/SP (см. regscan.c).
 * -DMODE=0 : состояние GIC/CPU:  r11=GICD_IGROUPR0, sp=GICD_ISENABLER0,
 *            pc.d = (GICD_CTLR&3) | (GICC_CTLR&0xff)<<2 | (GICC_PMR&0xff)<<10 | (CPSR&0x1f)<<18
 * -DMODE=1 : запускаем CNTV (виртуальный, ID27) и CNTP (физический; в Secure-состоянии это secure-таймер ID29) на 1 мс:
 *            r11=ISPENDR0 после CNTV, sp=ISPENDR0 после CNTP,
 *            pc.d = (CNTV_CTL&7) | (CNTP_CTL&7)<<3 | (HPPIR_v&0x3ff)<<6 | (HPPIR_p&0x3ff)<<16
 *   -DIGR=<val>  : перед MODE=1 записать GICD_IGROUPR0 (0 = все в Group 0, 0xffffffff = все в Group 1)
 * pc = 0xA0000000 | (d << 2); значения читать: PC = 0xA0000000+d*4 (+8 в ARM) */
typedef unsigned int u32;
#define R(a) (*(volatile u32 *)(a))
#define GPT  0x10008000u
#define GICD 0x10211000u
#define GICC 0x10212000u

static void report(u32 a, u32 b, u32 d)
{
	u32 pcaddr = 0xA0000000u | ((d << 2) & 0x1ffffffcu);
	R(pcaddr) = 0xeafffffe;
	asm volatile("dsb\n isb\n mov r11, %0\n mov sp, %1\n bx %2\n" :: "r"(a), "r"(b), "r"(pcaddr) : "memory");
	for (;;) ;
}
static inline u32 cpsr(void) { u32 v; asm volatile("mrs %0, cpsr" : "=r"(v)); return v; }
static void spin(u32 n) { for (volatile u32 i = 0; i < n; i++) ; }

void main(void)
{
#if MODE == 5
	/* GPT1 (0x10008000, регистры как в timer-mediatek.c): oneshot 1 мс -> смотрим IRQ_STA, GIC pending SPI112 (ID144) */
	u32 sta, cnt, pend, hp;
	R(GPT + 0x00) = 0; R(GPT + 0x08) = 0x3f;                    /* IRQ_EN=0, ACK all */
	R(GPT + 0x14) = 0;                                           /* CLK: SYS13M, DIV1 */
	R(GPT + 0x1c) = 13000;                                       /* CMP */
	R(GPT + 0x00) = 1;                                           /* IRQ_EN timer1 */
	R(GICD + 0x110) |= (1u << 16);                               /* ISENABLER4: ID144 */
	*(volatile unsigned char *)(GICD + 0x400 + 144) = 0x80;
	*(volatile unsigned char *)(GICD + 0x800 + 144) = 1;         /* ITARGETSR -> CPU0 */
	R(GICC + 4) = 0xff; R(GICC) = 1; R(GICD) = 1;
	R(GPT + 0x10) = (0u << 4) | 1 | 2;                           /* oneshot, enable, clear */
	spin(10000000);
	sta = R(GPT + 0x04); cnt = R(GPT + 0x18);
	pend = R(GICD + 0x210); hp = R(GICC + 0x18);
	report(cnt, pend, (sta & 0x3f) | ((hp & 0x3ff) << 6) | ((R(GPT + 0x10) & 0xff) << 16));   /* r11=GPT1 CNT, sp=ISPENDR4, d=STA | HPPIR<<6 | CTRL<<16 */
#elif MODE == 4
	volatile u32 *b = (volatile u32 *)CPUX_BASE;
	u32 s0[32], s1[32], c, chg = 0, nz = 0;
	b[1] = 0; c = b[0]; b[1] = 0; b[0] = (c & ~0x700u) | 0x200u | 1u;      /* DIV2 + EN */
	for (int i = 0; i < 32; i++) { b[1] = i * 4; s0[i] = b[0]; }
	spin(10000000);
	for (int i = 0; i < 32; i++) { b[1] = i * 4; s1[i] = b[0]; if (s1[i] != s0[i]) chg |= 1u << i; if (s1[i]) nz |= 1u << i; }
	report(chg, nz, s1[0] & 0x7ff);   /* r11=маска изменившихся индексов (бит i = индекс 4*i), sp=маска ненулевых, d=CTRL */
#elif MODE == 3
	/* CPUXGPT (MCUSYS) @CPUX_BASE: CON=+0, IDX=+4, индекс 0 = GLOBAL_CTRL (bit0 EN, bits10:8 DIV) — как в timer-mediatek-cpux.c */
	volatile u32 *b = (volatile u32 *)CPUX_BASE;
	u32 c0, c1, a0, a1, g0, g1;
	b[1] = 0; c0 = b[0];                                             /* исходное GLOBAL_CTRL */
	b[1] = 0; b[0] = (c0 & ~0x700u) | 0x200u;                        /* DIV2 */
	b[1] = 0; c1 = b[0]; b[1] = 0; b[0] = c1 | 1u;                   /* EN */
	b[1] = 0; c1 = b[0];
	asm volatile("mrrc p15,0,%0,r9,c14" : "=r"(a0) :: "r9");
	asm volatile("mrrc p15,1,%0,r9,c14" : "=r"(g0) :: "r9");
	spin(10000000);
	asm volatile("mrrc p15,0,%0,r9,c14" : "=r"(a1) :: "r9");
	asm volatile("mrrc p15,1,%0,r9,c14" : "=r"(g1) :: "r9");
	report(a1 - a0, c0, c1 & 0x7ff | ((g1 - g0) ? 0x10000u : 0));   /* r11=ΔCNTPCT, sp=исходный CTRL, d=новый CTRL | флаг «CNTVCT идёт» */
#elif MODE == 2
	u32 f, a0, a1, g0, g1;
	asm volatile("mrc p15,0,%0,c14,c0,0" : "=r"(f));                       /* CNTFRQ */
	asm volatile("mrrc p15,0,%0,r9,c14" : "=r"(a0) :: "r9");               /* CNTPCT lo */
	asm volatile("mrrc p15,1,%0,r9,c14" : "=r"(g0) :: "r9");               /* CNTVCT lo */
	spin(10000000);
	asm volatile("mrrc p15,0,%0,r9,c14" : "=r"(a1) :: "r9");
	asm volatile("mrrc p15,1,%0,r9,c14" : "=r"(g1) :: "r9");
	report(a1 - a0, g1 - g0, f);       /* r11 = ΔCNTPCT, sp = ΔCNTVCT, d = CNTFRQ */
#elif MODE == 0
	u32 d = (R(GICD) & 3) | ((R(GICC) & 0xff) << 2) | ((R(GICC + 4) & 0xff) << 10) | ((cpsr() & 0x1f) << 18);
	report(R(GICD + 0x80), R(GICD + 0x100), d);
#else
	u32 hv, hp, pv, pp, cv, cp;
#ifdef IGR
	R(GICD + 0x80) = IGR;
#endif
	R(GICD + 0x100) = (1u << 27) | (1u << 29) | (1u << 30);      /* ISENABLER0 */
	for (u32 id = 27; id <= 30; id++) *(volatile unsigned char *)(GICD + 0x400 + id) = 0x80;
	R(GICC + 4) = 0xff; R(GICC) = 1; R(GICD) = 1;
	asm volatile("dsb\n isb");
	/* виртуальный таймер: TVAL=13000 (1 мс при 13 МГц), CTL=1 */
	asm volatile("mcr p15,0,%0,c14,c3,0" :: "r"(13000));
	asm volatile("mcr p15,0,%0,c14,c3,1" :: "r"(1));
	spin(10000000);
	asm volatile("mrc p15,0,%0,c14,c3,1" : "=r"(cv));
	pv = R(GICD + 0x200); hv = R(GICC + 0x18);
	asm volatile("mcr p15,0,%0,c14,c3,1" :: "r"(0));
	/* физический (в Secure-состоянии = secure PL1 timer, ID29) */
	asm volatile("mcr p15,0,%0,c14,c2,0" :: "r"(13000));
	asm volatile("mcr p15,0,%0,c14,c2,1" :: "r"(1));
	spin(10000000);
	asm volatile("mrc p15,0,%0,c14,c2,1" : "=r"(cp));
	pp = R(GICD + 0x200); hp = R(GICC + 0x18);
	asm volatile("mcr p15,0,%0,c14,c2,1" :: "r"(0));
	report(pv, pp, (cv & 7) | ((cp & 7) << 3) | ((hv & 0x3ff) << 6) | ((hp & 0x3ff) << 16));
#endif
}
