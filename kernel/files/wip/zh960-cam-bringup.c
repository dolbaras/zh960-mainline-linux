// SPDX-License-Identifier: GPL-2.0
/*
 * Камеры ZH960 (MT6582): отладочный «пульт» для bring-up — питание, клоки, MCLK, пины, I2C, peek/poke.
 *
 * Не драйвер камеры, а инструмент: каждая команда выполняется из debugfs без пересборки ядра/модуля.
 *   echo "cmd args" > /sys/kernel/debug/zh960-cam/cmd ; cat /sys/kernel/debug/zh960-cam/out
 *
 * Команды:
 *   pwr on|off              домен ISP (SPM) + затворы IMGSYS + мультиплексор CAMTG + пины CMMCLK/MIPI
 *   rails on|off            VCAMD 1,8 -> VCAMA 2,8 -> VCAM_IO 1,8 -> VCAM_AF 2,8 (порядок как на стоке)
 *   mclk on|off [div]       TG1 SENINF: MCLK = источник/div (48 МГц / 2 = 24 МГц по умолчанию)
 *   pdn main|front 0|1      вывод PDN;  rst main|front 0|1 — вывод RST
 *   seq main|front|off      полная последовательность питания «как на стоке» (+ чтение chip-id)
 *   scan                    перебор I2C-адресов шины 1
 *   rd <addr7> <reg>        чтение регистра сенсора (8 бит)
 *   wr <addr7> <reg> <val>  запись регистра сенсора
 *   peek <phys>             чтение 32-битного регистра
 *   poke <phys> <val>       запись 32-битного регистра
 *   pinmux <pin> <mode>     режим пина (0x600 + pin/5*0x10, 3 бита)

 *   csi main|front [lines] [settle]  включить приёмник MIPI CSI-2 (аналоговая часть, калибровка, линии)
 *   csidump                 регистры CSI-2 приёмника (ошибки, FSM)
 *   stream [lines]          таблица инициализации GC2355 и старт потока
 *   cap <w> <h> [bits] [flags]  один RAW-кадр в буфер, читать /sys/kernel/debug/zh960-cam/frame (flags&1: включить CAM_EN)
 *   dump                    состояние: SPM ISP, IMG_CG, CLK_CFG_1, SENINF TG1
 * Источники регистров: downstream camera_isp.c, seninf_drv.cpp, mt_spm_mtcmos.c, kd_camera_hw.c (стоковая таблица pinSet).
 */
#include <linux/debugfs.h>
#include <linux/dma-mapping.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "gc2355-regs.h"
#include "gc030a-regs.h"

#define SPM_BASE		0x10006000
#define SPM_POWERON_CONFIG_EN	0x000
#define SPM_ISP_PWR_CON		0x238
#define SPM_PWR_STATUS		0x60c
#define SPM_PWR_STATUS_S	0x610
#define SPM_KEY			(0x0b16 << 16)
#define PWR_RST_B		BIT(0)
#define PWR_ISO			BIT(1)
#define PWR_ON			BIT(2)
#define PWR_ON_S		BIT(3)
#define PWR_CLK_DIS		BIT(4)
#define SRAM_PDN		(0xf << 8)
#define ISP_SRAM_ACK		(0x3 << 12)
#define ISP_PWR_STA		BIT(5)

#define IMGSYS_BASE		0x15000000
#define IMG_CG_CON		0x0
#define IMG_CG_SET		0x4
#define IMG_CG_CLR		0x8
#define IMG_CG_MASK		0x3e1

#define TOPCKGEN_BASE		0x10000000
#define CLK_CFG_1		0x50
#define CAMTG_SEL_MASK		0x07000000
#define CAMTG_PDN		0x80000000

#define SENINF_BASE		0x15008000
#define SENINF_TOP_CTRL		0x000
#define SENINF_TG1_PH_CNT	0x300
#define SENINF_TG1_SEN_CK	0x304

#define PINMUX_BASE		0x10005000
#define MIPIRX_ANA_BASE		0x10010000	/* аналоговая часть CSI-2 PHY: +0x800 */
#define MIPIRX_CFG_BASE		0x1500c000	/* конфигурация/калибровка MIPI RX */
#define ISP_BASE		0x15004000
#define CAM_CTL_START		0x000
#define CAM_CTL_EN1		0x004
#define CAM_CTL_DMA_EN		0x00c
#define CAM_CTL_FMT_SEL		0x010
#define CAM_CTL_SEL		0x018
#define CAM_CTL_INT_EN		0x020
#define CAM_CTL_INT_STATUS	0x024
#define CAM_CTL_SW_CTL		0x05c
#define CAM_CTL_EN1_SET		0x080
#define CAM_CTL_EN1_CLR		0x084
#define CAM_CTL_DMA_EN_SET	0x090
#define CAM_CTL_DMA_EN_CLR	0x094
#define CAM_CTL_FMT_SEL_SET	0x098
#define CAM_CTL_FMT_SEL_CLR	0x09c
#define CAM_CTL_SEL_SET		0x0a0
#define CAM_CTL_SEL_CLR		0x0a4
#define CAM_CTL_CLK_EN		0x150
#define CAM_IMGO_BASE_ADDR	0x300
#define CAM_IMGO_OFST_ADDR	0x304
#define CAM_IMGO_XSIZE		0x308
#define CAM_IMGO_YSIZE		0x30c
#define CAM_IMGO_STRIDE		0x310
#define CAM_IMGO_CON		0x314
#define CAM_IMGO_CON2		0x318
#define CAM_IMGO_CROP		0x31c
#define CAM_TG_SEN_MODE		0x410
#define CAM_TG_VF_CON		0x414
#define CAM_TG_SEN_GRAB_PXL	0x418
#define CAM_TG_SEN_GRAB_LIN	0x41c
#define CAM_TG_PATH_CFG		0x420
#define CAM_TG_SOF_CNT		0x430
#define CAM_TG_ERR_CTL		0x43c
#define CAM_TG_DAT_NO		0x440
#define CAM_TG_FRM_CNT_ST	0x444
#define CAM_TG_FRMSIZE_ST	0x448
#define CAM_TG_INTER_ST		0x44c
#define SENINF1_CTRL		0x010
#define SENINF1_CSI2_CTRL	0x100
#define SENINF1_CSI2_DELAY	0x104
#define SENINF1_CSI2_INTEN	0x108
#define SENINF1_CSI2_INTSTA	0x10c
#define SENINF1_CSI2_LNMUX	0x128

#define MAIN_I2C_ADDR		0x3c	/* GC2355: 0x78 >> 1 */
#define FRONT_I2C_ADDR		0x21	/* GC030A: 0x42 >> 1 */

struct zcam {
	struct device *dev;
	struct regulator *vcamd, *vcama, *vcamio, *vcamaf;
	struct gpio_desc *main_rst, *main_pdn, *front_rst, *front_pdn;
	struct i2c_adapter *adap;
	void __iomem *spm, *img, *top, *seninf, *pin, *ana, *mcfg, *isp;
	void *frame;
	dma_addr_t frame_dma;
	size_t frame_size, frame_len;
	bool rails_on, pwr_on, mclk_on;
	struct dentry *dir;
	char out[4096];
	int outlen;
	struct mutex lock;
};

static struct zcam *Z;

static void say(struct zcam *z, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	z->outlen += vscnprintf(z->out + z->outlen, sizeof(z->out) - z->outlen, fmt, ap);
	va_end(ap);
}

static void spm_rmw(struct zcam *z, u32 clr, u32 set)
{
	u32 v = readl(z->spm + SPM_ISP_PWR_CON);

	writel((v & ~clr) | set, z->spm + SPM_ISP_PWR_CON);
}

static bool isp_status(struct zcam *z)
{
	return (readl(z->spm + SPM_PWR_STATUS) & ISP_PWR_STA) &&
	       (readl(z->spm + SPM_PWR_STATUS_S) & ISP_PWR_STA);
}

static int isp_domain(struct zcam *z, bool on)
{
	int i;

	writel(SPM_KEY | BIT(0), z->spm + SPM_POWERON_CONFIG_EN);
	if (on) {
		spm_rmw(z, 0, PWR_ON);
		spm_rmw(z, 0, PWR_ON_S);
		for (i = 0; i < 2000 && !isp_status(z); i++)
			usleep_range(10, 20);
		if (!isp_status(z))
			return -ETIMEDOUT;
		spm_rmw(z, PWR_CLK_DIS, 0);
		spm_rmw(z, PWR_ISO, 0);
		spm_rmw(z, 0, PWR_RST_B);
		spm_rmw(z, SRAM_PDN, 0);
		for (i = 0; i < 1000 && (readl(z->spm + SPM_ISP_PWR_CON) & ISP_SRAM_ACK); i++)
			udelay(5);
	} else {
		spm_rmw(z, 0, SRAM_PDN);
		for (i = 0; i < 1000 && (readl(z->spm + SPM_ISP_PWR_CON) & ISP_SRAM_ACK) != ISP_SRAM_ACK; i++)
			udelay(5);
		spm_rmw(z, 0, PWR_ISO);
		spm_rmw(z, PWR_RST_B, PWR_CLK_DIS);
		spm_rmw(z, PWR_ON | PWR_ON_S, 0);
		for (i = 0; i < 2000 && (readl(z->spm + SPM_PWR_STATUS) & ISP_PWR_STA); i++)
			usleep_range(10, 20);
	}
	return 0;
}

static void pin_mode(struct zcam *z, u32 pin, u32 mode)
{
	u32 reg = 0x600 + (pin / 5) * 0x10, sh = (pin % 5) * 3, v;

	v = readl(z->pin + reg);
	writel((v & ~(7u << sh)) | ((mode & 7u) << sh), z->pin + reg);
}

static u32 pin_get_mode(struct zcam *z, u32 pin)
{
	return (readl(z->pin + 0x600 + (pin / 5) * 0x10) >> ((pin % 5) * 3)) & 7;
}

static int cam_pwr(struct zcam *z, bool on)
{
	int ret, p;

	if (on) {
		ret = isp_domain(z, true);
		if (ret) {
			say(z, "ISP-домен не включился\n");
			return ret;
		}
		/* затворы IMGSYS: CLR = включить */
		writel(IMG_CG_MASK, z->img + IMG_CG_CLR);
		/* CAMTG: источник 1 (48 МГц), сбросить бит выключения */
		writel((readl(z->top + CLK_CFG_1) & ~(CAMTG_SEL_MASK | CAMTG_PDN)) | (1u << 24),
		       z->top + CLK_CFG_1);
		/* CMMCLK (GPIO122) -> режим 1; MIPI-пины 153..156 -> режим 1 */
		pin_mode(z, 122, 1);
		for (p = 153; p <= 156; p++)
			pin_mode(z, p, 1);
		z->pwr_on = true;
	} else {
		for (p = 153; p <= 156; p++)
			pin_mode(z, p, 2);
		pin_mode(z, 122, 0);
		writel(readl(z->top + CLK_CFG_1) | CAMTG_PDN, z->top + CLK_CFG_1);
		writel(IMG_CG_MASK, z->img + IMG_CG_SET);
		isp_domain(z, false);
		z->pwr_on = false;
	}
	return 0;
}

static int cam_rails(struct zcam *z, bool on)
{
	int ret;

	if (on) {
		if (z->rails_on)
			return 0;
		ret = regulator_enable(z->vcamd);
		if (ret)
			return ret;
		msleep(10);
		ret = regulator_enable(z->vcama);
		if (ret)
			return ret;
		msleep(5);
		ret = regulator_enable(z->vcamio);
		if (ret)
			return ret;
		msleep(10);
		ret = regulator_enable(z->vcamaf);
		if (ret)
			return ret;
		msleep(50);
		z->rails_on = true;
	} else {
		if (!z->rails_on)
			return 0;
		regulator_disable(z->vcamaf);
		regulator_disable(z->vcamio);
		regulator_disable(z->vcama);
		regulator_disable(z->vcamd);
		z->rails_on = false;
	}
	return 0;
}

static void cam_mclk(struct zcam *z, bool on, u32 div)
{
	u32 v;

	if (!on) {
		v = readl(z->seninf + SENINF_TG1_PH_CNT);
		writel(v & ~BIT(29), z->seninf + SENINF_TG1_PH_CNT);
		z->mclk_on = false;
		return;
	}
	if (div < 1)
		div = 2;
	/* seninf_drv.cpp setTg1PhaseCounter: CLKRS = 0, CLKFL = (cnt > 1) ? (cnt + 1) >> 1 : 1, CLKCNT = cnt */
	writel(readl(z->seninf + SENINF_TOP_CTRL) | 0x400, z->seninf + SENINF_TOP_CTRL);
	writel(((div & 0x3f) << 16) | ((div > 1) ? ((div + 1) >> 1) : 1), z->seninf + SENINF_TG1_SEN_CK);
	v = readl(z->seninf + SENINF_TG1_PH_CNT) & 0x4fffffb8;
	v |= BIT(31) | BIT(29) | (((div & 1) ? 0 : 1) << 2) | 1;
	writel(v, z->seninf + SENINF_TG1_PH_CNT);
	usleep_range(1000, 2000);
	z->mclk_on = true;
}

static int i2c_rd(struct zcam *z, u16 addr, u8 reg, u8 *val)
{
	struct i2c_msg m[2] = {
		{ .addr = addr, .flags = 0, .len = 1, .buf = &reg },
		{ .addr = addr, .flags = I2C_M_RD, .len = 1, .buf = val },
	};
	int ret = i2c_transfer(z->adap, m, 2);

	return ret == 2 ? 0 : (ret < 0 ? ret : -EIO);
}

static int i2c_wr(struct zcam *z, u16 addr, u8 reg, u8 val)
{
	u8 b[2] = { reg, val };
	struct i2c_msg m = { .addr = addr, .flags = 0, .len = 2, .buf = b };
	int ret = i2c_transfer(z->adap, &m, 1);

	return ret == 1 ? 0 : (ret < 0 ? ret : -EIO);
}

static struct gpio_desc *pick(struct zcam *z, const char *which, bool rst)
{
	bool front = !strcmp(which, "front");

	return rst ? (front ? z->front_rst : z->main_rst) : (front ? z->front_pdn : z->main_pdn);
}

static void read_id(struct zcam *z, u16 addr, bool front)
{
	u8 hi = 0, lo = 0;
	int a, b;

	if (!front) {
		a = i2c_rd(z, addr, 0xf0, &hi);
		b = i2c_rd(z, addr, 0xf1, &lo);
		say(z, "GC2355 id @0x%02x: f0=0x%02x f1=0x%02x (ret %d,%d) %s\n", addr, hi, lo, a, b,
		    (!a && !b && hi == 0x23 && lo == 0x55) ? "ВЕРНО" : "нет");
	} else {
		a = i2c_rd(z, addr, 0xf0, &hi);
		b = i2c_rd(z, addr, 0xf1, &lo);
		say(z, "GC030A id @0x%02x: f0=0x%02x f1=0x%02x (ret %d,%d)\n", addr, hi, lo, a, b);
	}
}


static void rmw(void __iomem *a, u32 clr, u32 set)
{
	writel((readl(a) & ~clr) | set, a);
}

/*
 * Включение приёмника MIPI CSI-2 (seninf_drv.cpp: initTg1CSI2(1) + setTg1CSI2): пины, аналоговая часть, калибровка, мультиплексор линий.
 * lanes — число линий данных (1 или 2), settle — задержка HS-settle.
 */
static void cam_csi(struct zcam *z, bool front, u32 lanes, u32 settle)
{
	void __iomem *A = z->ana + 0x800;
	void __iomem *C = z->mcfg;
	int p, i;

	rmw(A + 0x48, 0x3c0, 0);		/* GPI: сброс битов 9:6 */
	rmw(A + 0x4c, 0x01041041, 0);
	rmw(A + 0x50, 1, 0);
	rmw(z->pin + 0x910, 0x80, 0);					/* IES параллельных пинов выкл. */

	if (!front) {
		for (p = 147; p <= 156; p++)
			pin_mode(z, p, 1);
		rmw(A + 0x00, 0, 0x08);
		for (i = 1; i <= 4; i++)
			rmw(A + i * 4, 0, 0x08);
		rmw(A + 0x00, 0x10, 0);
		rmw(A + 0x0c, 0x10, 0);
		rmw(A + 0x10, 0x10, 0);
		for (i = 1; i <= 4; i++)
			rmw(A + i * 4, 0, 1);				/* LNRDx_LDO_OUT_EN */
		rmw(A + 0x20, 0xc, 0);
		writel((readl(C + 0x24) & 0xffffff) | 0xe4000000, C + 0x24);
	} else {
		for (p = 141; p <= 146; p++)
			pin_mode(z, p, 1);
		rmw(A + 0x00, 0, 0x10);
		rmw(A + 0x0c, 0, 0x10);
		rmw(A + 0x10, 0, 0x10);
		rmw(A + 0x00, 0x08, 0);
		for (i = 1; i <= 4; i++)
			rmw(A + i * 4, 0x08, 0);
		rmw(A + 0x0c, 0, 1);
		rmw(A + 0x10, 0, 1);
		rmw(A + 0x20, 0xc, 0xc);
		udelay(1);
		writel((readl(C + 0x24) & 0xffffff) | 0x1b000000, C + 0x24);
	}
	rmw(A + 0x24, 0, 3);						/* BG_CORE_EN */
	usleep_range(30, 60);
	rmw(A + 0x20, 0, 1);						/* LDO_CORE_EN */
	udelay(1);
	rmw(A + 0x00, 0, 1);						/* LNRC_LDO_OUT_EN */
	rmw(C + 0x24, 0, 0x80000);					/* HW_CAL_START */
	rmw(C + 0x38, 0, 1);						/* SW_CTRL_MODE */
	writel(0x1541, C + 0x3c);
	rmw(C + 0x38, 0, 4);
	usleep_range(500, 1000);
	say(z, "калибровка MIPI RX: 0x44=0x%08x 0x48=0x%08x\n", readl(C + 0x44), readl(C + 0x48));
	rmw(C + 0x38, 1, 0);
	rmw(A + 0x20, 0x20, 0x02);					/* прежние аналоговые умолчания */
	for (i = 1; i <= 4; i++)
		rmw(A + i * 4, 0x00400000, 0);
	writel(front ? 0x1b : 0xe4, z->seninf + SENINF1_CSI2_LNMUX);

	/* setTg1CSI2 */
	rmw(z->seninf + SENINF1_CTRL, 0xf000, 0);
	writel((settle & 0xff) << 16, z->seninf + SENINF1_CSI2_DELAY);
	rmw(z->seninf + SENINF1_CSI2_INTEN, 0, 0x7);
	writel(readl(z->seninf + SENINF1_CSI2_INTSTA), z->seninf + SENINF1_CSI2_INTSTA);
	/* DLANE1..3_EN — только дополнительные линии (линия 0 включена всегда); порядок ECC заголовка = 1 (SensorPacketECCOrder) */
	writel((1 << 10) | (1 << 5) | (1 << 4) | (((1 << (lanes - 1)) - 1) << 1) | 1, z->seninf + SENINF1_CSI2_CTRL);
	rmw(z->seninf + SENINF1_CTRL, 0x403, 0x3);
	rmw(z->seninf + SENINF1_CTRL, 0x3, 0);
	say(z, "CSI-2 %s: линий %u, settle 0x%02x; CSI2_CTRL=0x%08x INTSTA=0x%08x\n", front ? "front" : "main", lanes, settle,
	    readl(z->seninf + SENINF1_CSI2_CTRL), readl(z->seninf + SENINF1_CSI2_INTSTA));
}

static void cam_csi_dump(struct zcam *z)
{
	say(z, "SENINF1_CTRL=0x%08x CSI2_CTRL=0x%08x INTSTA=0x%08x LNMUX=0x%08x\n", readl(z->seninf + SENINF1_CTRL),
	    readl(z->seninf + SENINF1_CSI2_CTRL), readl(z->seninf + SENINF1_CSI2_INTSTA), readl(z->seninf + SENINF1_CSI2_LNMUX));
	say(z, "CSI2: ECCDBG=0x%08x CRCDBG=0x%08x DBG=0x%08x SHORT=0x%08x LNFSM=0x%08x HSYNC=0x%08x\n",
	    readl(z->seninf + 0x110), readl(z->seninf + 0x114), readl(z->seninf + 0x118), readl(z->seninf + 0x120),
	    readl(z->seninf + 0x124), readl(z->seninf + 0x12c));
	say(z, "SENINF1_SIZE=0x%08x DEBUG1..3=0x%08x 0x%08x 0x%08x\n", readl(z->seninf + 0x1c), readl(z->seninf + 0x20),
	    readl(z->seninf + 0x24), readl(z->seninf + 0x28));
}

/* Фронтальная камера GC030A: инициализация и старт потока (1 линия, 640x480) */
static int cam_gc030a_stream(struct zcam *z)
{
	size_t i;
	int ret = 0;

	for (i = 0; i < ARRAY_SIZE(gc030a_init) && !ret; i++) {
		if (gc030a_init[i].reg < 0)
			msleep(gc030a_init[i].val);
		else
			ret = i2c_wr(z, FRONT_I2C_ADDR, gc030a_init[i].reg, gc030a_init[i].val);
	}
	for (i = 0; i < ARRAY_SIZE(gc030a_stream) && !ret; i++)
		ret = i2c_wr(z, FRONT_I2C_ADDR, gc030a_stream[i].reg, gc030a_stream[i].val);
	say(z, "GC030A: инициализация и старт потока, ret=%d\n", ret);
	return ret;
}

/* Включить поток сенсора по таблицам (gc2355-regs.h) */
static int cam_gc2355_stream(struct zcam *z, u32 lanes)
{
	size_t n = lanes == 2 ? ARRAY_SIZE(gc2355_init_2lane) : ARRAY_SIZE(gc2355_init_1lane);
	size_t i;
	int ret = 0;

	for (i = 0; i < n && !ret; i++) {
		s16 r = lanes == 2 ? gc2355_init_2lane[i].reg : gc2355_init_1lane[i].reg;
		u8 v = lanes == 2 ? gc2355_init_2lane[i].val : gc2355_init_1lane[i].val;

		if (r < 0)
			msleep(v);
		else
			ret = i2c_wr(z, MAIN_I2C_ADDR, r, v);
	}
	if (ret) {
		say(z, "инициализация GC2355: ошибка I2C %d на записи %zu\n", ret, i);
		return ret;
	}
	n = lanes == 2 ? ARRAY_SIZE(gc2355_stream_2lane) : ARRAY_SIZE(gc2355_stream_1lane);
	for (i = 0; i < n && !ret; i++)
		ret = i2c_wr(z, MAIN_I2C_ADDR, lanes == 2 ? gc2355_stream_2lane[i].reg : gc2355_stream_1lane[i].reg,
			     lanes == 2 ? gc2355_stream_2lane[i].val : gc2355_stream_1lane[i].val);
	say(z, "GC2355: инициализация и старт потока (%u линия), ret=%d\n", lanes, ret);
	return ret;
}


/*
 * Один RAW-кадр: TG1 -> PAK -> IMGO в когерентный буфер (без M4U). Порядок — по IC-сценарию CamIOPipe.cpp (ISP выключен),
 * регистры DMAO_B::_config / setTg1* из seninf_drv.cpp. fmt: 8, 10 или 12 бит (TG1_FMT = 0/1/2).
 */
static int cam_capture(struct zcam *z, u32 w, u32 h, u32 bits, u32 flags)
{
	void __iomem *I = z->isp;
	u32 bytes_line = (w * bits + 7) / 8, st, i;
	size_t need;

	bytes_line = (bytes_line + 15) & ~15u;
	need = (size_t)bytes_line * h;
	if (!z->frame || z->frame_size < need) {
		if (z->frame)
			dma_free_coherent(z->dev, z->frame_size, z->frame, z->frame_dma);
		z->frame = dma_alloc_coherent(z->dev, need, &z->frame_dma, GFP_KERNEL);
		z->frame_size = z->frame ? need : 0;
		if (!z->frame) {
			say(z, "нет памяти на кадр %zu байт\n", need);
			return -ENOMEM;
		}
	}
	memset(z->frame, 0xa5, need);

	writel(0x0001ffff, I + CAM_CTL_CLK_EN);
	/* сброс TG/конвейера */
	writel(0, I + CAM_TG_VF_CON);
	writel(readl(I + CAM_CTL_INT_STATUS), I + CAM_CTL_INT_STATUS);
	writel(1, I + CAM_CTL_SW_CTL);
	udelay(10);
	if (flags & 16) {			/* как ISP_Reset вендорного драйвера: SW_RST, затем HW_RST */
		writel(5, I + CAM_CTL_SW_CTL);
		udelay(10);
		writel(4, I + CAM_CTL_SW_CTL);
		udelay(10);
	}
	writel(0, I + CAM_CTL_SW_CTL);
	udelay(10);

	/* SENINF -> TG (setTg1InputCfg, MIPI): MUX_EN, PAD2CAM=0, FIFO push/flush, один пиксель за такт; pclk без гейтинга */
	rmw(z->seninf + SENINF_TOP_CTRL, 0, 0xc00);
	writel((readl(z->seninf + SENINF1_CTRL) & 0x0000007f) | 0x80000000 | (0x1b << 22) | (0x1f << 16) | ((flags & 0x4000) ? (((flags >> 12) & 3) << 9) : ((flags & 2) ? 0 : 0x200)) | ((flags & 0x8000) ? 0x80 : 0) |
	       ((flags & 4) ? 0x1000 : 0) | (((flags >> 8) & 7) << 28),
	       z->seninf + SENINF1_CTRL);
	writel(0x1, I + CAM_TG_SEN_MODE);					/* CMOS_EN */
	writel(0x5, I + CAM_TG_SEN_MODE);					/* + SOT_MODE, SOF_SRC = 0 */
	writel(readl(I + CAM_TG_PATH_CFG) & ~3u, I + CAM_TG_PATH_CFG);
	writel(((w & 0x7fff) << 16) | 0, I + CAM_TG_SEN_GRAB_PXL);
	writel(((h & 0x7fff) << 16) | 0, I + CAM_TG_SEN_GRAB_LIN);

	/* формат: TG1_FMT [18:16] = 0/1/2 (RAW8/10/12), CAM_IN_FMT/CAM_OUT_FMT [11:8]/[15:12] = bayer (0/1) */
	writel(0x7ff00, I + CAM_CTL_FMT_SEL_CLR);
	writel(((bits == 8 ? 0 : bits == 10 ? 1 : 2) << 16) | (bits == 8 ? 0x0000 : 0x1100), I + CAM_CTL_FMT_SEL_SET);
	writel(BIT(6) | BIT(4), I + CAM_CTL_SEL_SET);				/* TDR_SEL, PASS1_DB_EN */

	/* IMGO */
	writel(z->frame_dma, I + CAM_IMGO_BASE_ADDR);
	writel(0, I + CAM_IMGO_OFST_ADDR);
	writel(bytes_line - 1, I + CAM_IMGO_XSIZE);
	writel(h - 1, I + CAM_IMGO_YSIZE);
	writel(bytes_line, I + CAM_IMGO_STRIDE);
	writel(0x08141450, I + CAM_IMGO_CON);
	writel(0x00141400, I + CAM_IMGO_CON2);
	writel(0, I + CAM_IMGO_CROP);

	writel(BIT(0) | BIT(12) | ((flags & 1) ? BIT(30) : 0), I + CAM_CTL_EN1_SET);	/* TG1_EN, PAK_EN (+ CAM_EN) */
	writel(BIT(0), I + CAM_CTL_DMA_EN_SET);					/* IMGO_EN */
	writel(0x3fffffff, I + CAM_CTL_INT_EN);

	/* запуск: один кадр */
	writel(0x1000 | BIT(1), I + CAM_TG_VF_CON);				/* SPDELAY_MODE + SINGLE_MODE */
	writel(0x1000 | BIT(1) | BIT(0), I + CAM_TG_VF_CON);			/* + VFDATA_EN */
	for (i = 0; i < 300; i++) {
		st = readl(I + CAM_CTL_INT_STATUS);
		if (st & (BIT(10) | BIT(1) | BIT(4)))
			break;
		msleep(10);
	}
	msleep(50);
	z->frame_len = need;
	say(z, "захват %ux%u %u бит: INT_STATUS=0x%08x SOF_CNT=0x%08x FRM_CNT=0x%08x FRMSIZE=0x%08x INTER_ST=0x%08x ERR=0x%08x\n", w, h, bits,
	    readl(I + CAM_CTL_INT_STATUS), readl(I + CAM_TG_SOF_CNT), readl(I + CAM_TG_FRM_CNT_ST), readl(I + CAM_TG_FRMSIZE_ST),
	    readl(I + CAM_TG_INTER_ST), readl(I + CAM_TG_ERR_CTL));
	say(z, "буфер %zu байт (%u в строке), первые байты: %*ph\n", need, bytes_line, 16, z->frame);
	if (!(flags & 8))
		writel(0, I + CAM_TG_VF_CON);
	return 0;
}

static int cam_seq(struct zcam *z, const char *which)
{
	bool front = !strcmp(which, "front");
	struct gpio_desc *pdn = pick(z, which, false), *rst = pick(z, which, true);
	int ret;

	/* остальная камера — в состоянии «выключена» (PDN=1, RST=0) */
	gpiod_direction_output(z->main_pdn, 1);
	gpiod_direction_output(z->main_rst, 0);
	gpiod_direction_output(z->front_pdn, 1);
	gpiod_direction_output(z->front_rst, 0);

	ret = cam_pwr(z, true);
	if (ret)
		return ret;
	ret = cam_rails(z, true);
	if (ret) {
		say(z, "питание не включилось: %d\n", ret);
		return ret;
	}
	cam_mclk(z, true, 2);
	msleep(5);
	gpiod_set_value(pdn, 1);
	msleep(2);
	gpiod_set_value(pdn, 0);
	msleep(2);
	gpiod_set_value(rst, 0);
	msleep(2);
	gpiod_set_value(rst, 1);
	msleep(20);
	say(z, "питание %s включено, MCLK 24 МГц (если источник 48 МГц)\n", which);
	read_id(z, front ? FRONT_I2C_ADDR : MAIN_I2C_ADDR, front);
	return 0;
}

static void cam_off(struct zcam *z)
{
	gpiod_direction_output(z->main_pdn, 1);
	gpiod_direction_output(z->main_rst, 0);
	gpiod_direction_output(z->front_pdn, 1);
	gpiod_direction_output(z->front_rst, 0);
	cam_mclk(z, false, 0);
	cam_rails(z, false);
	cam_pwr(z, false);
}

static void dump(struct zcam *z)
{
	say(z, "SPM ISP_PWR_CON=0x%08x STATUS=0x%08x/0x%08x (бит5=%d)\n", readl(z->spm + SPM_ISP_PWR_CON),
	    readl(z->spm + SPM_PWR_STATUS), readl(z->spm + SPM_PWR_STATUS_S), isp_status(z));
	if (isp_status(z)) {
		say(z, "IMG_CG_CON=0x%08x (1=закрыт)\n", readl(z->img + IMG_CG_CON));
		say(z, "SENINF TOP=0x%08x PH_CNT=0x%08x SEN_CK=0x%08x\n", readl(z->seninf + SENINF_TOP_CTRL),
		    readl(z->seninf + SENINF_TG1_PH_CNT), readl(z->seninf + SENINF_TG1_SEN_CK));
	}
	say(z, "CLK_CFG_1=0x%08x\n", readl(z->top + CLK_CFG_1));
	say(z, "пины: 122 mode=%u, 153..156 mode=%u %u %u %u; GPIO9=%d 10=%d 16=%d 18=%d\n", pin_get_mode(z, 122),
	    pin_get_mode(z, 153), pin_get_mode(z, 154), pin_get_mode(z, 155), pin_get_mode(z, 156),
	    gpiod_get_value(z->main_rst), gpiod_get_value(z->main_pdn), gpiod_get_value(z->front_rst),
	    gpiod_get_value(z->front_pdn));
	say(z, "rails=%d pwr=%d mclk=%d\n", z->rails_on, z->pwr_on, z->mclk_on);
}

static unsigned long num(const char *s)
{
	unsigned long v = 0;

	if (kstrtoul(s, 0, &v))
		return 0;
	return v;
}

static void do_cmd(struct zcam *z, char *line)
{
	char a[16] = "", b[16] = "";
	unsigned long x = 0, y = 0, w = 0;
	int n;

	z->outlen = 0;
	z->out[0] = 0;
	n = sscanf(line, "%15s %15s %li %li %li", a, b, &x, &y, &w);
	if (n < 1)
		return;

	if (!strcmp(a, "pwr")) {
		say(z, "pwr %s -> %d\n", b, cam_pwr(z, !strcmp(b, "on")));
	} else if (!strcmp(a, "rails")) {
		say(z, "rails %s -> %d\n", b, cam_rails(z, !strcmp(b, "on")));
	} else if (!strcmp(a, "mclk")) {
		if (!z->pwr_on) {
			say(z, "сначала pwr on\n");
		} else {
			cam_mclk(z, !strcmp(b, "on"), n >= 3 ? x : 2);
			say(z, "mclk %s\n", b);
		}
	} else if (!strcmp(a, "pdn") || !strcmp(a, "rst")) {
		struct gpio_desc *d = pick(z, b, !strcmp(a, "rst"));

		gpiod_direction_output(d, x ? 1 : 0);
		say(z, "%s %s = %lu\n", a, b, x ? 1UL : 0UL);
	} else if (!strcmp(a, "seq")) {
		if (!strcmp(b, "off")) {
			cam_off(z);
			say(z, "выключено\n");
		} else {
			cam_seq(z, b);
		}
	} else if (!strcmp(a, "scan")) {
		int ad;
		u8 v;

		for (ad = 0x08; ad < 0x78; ad++)
			if (!i2c_rd(z, ad, 0xf0, &v))
				say(z, "ответ @0x%02x reg f0 = 0x%02x\n", ad, v);
		say(z, "scan завершён\n");
	} else if (!strcmp(a, "rd")) {
		u8 v = 0;
		int r = i2c_rd(z, num(b), x, &v);

		say(z, "rd %s 0x%02lx = 0x%02x (ret %d)\n", b, x, v, r);
	} else if (!strcmp(a, "wr")) {
		say(z, "wr -> %d\n", i2c_wr(z, num(b), x, y));
	} else if (!strcmp(a, "peek")) {
		unsigned long ph = num(b);
		void __iomem *m = ioremap(ph & ~0xfffUL, 0x1000);

		if (!m) {
			say(z, "ioremap не удался\n");
		} else {
			say(z, "[0x%08lx] = 0x%08x\n", ph, readl(m + (ph & 0xfff)));
			iounmap(m);
		}
	} else if (!strcmp(a, "poke")) {
		unsigned long ph = num(b);
		void __iomem *m = ioremap(ph & ~0xfffUL, 0x1000);

		if (!m) {
			say(z, "ioremap не удался\n");
		} else {
			writel(x, m + (ph & 0xfff));
			say(z, "[0x%08lx] <- 0x%08lx, читаем 0x%08x\n", ph, x, readl(m + (ph & 0xfff)));
			iounmap(m);
		}
	} else if (!strcmp(a, "pinmux")) {
		pin_mode(z, num(b), x);
		say(z, "pin %s -> mode %lu (прочитано %u)\n", b, x, pin_get_mode(z, num(b)));
	} else if (!strcmp(a, "csi")) {
		cam_csi(z, !strcmp(b, "front"), n >= 3 ? x : 1, n >= 4 ? y : 0x14);
	} else if (!strcmp(a, "csidump")) {
		cam_csi_dump(z);
	} else if (!strcmp(a, "stream")) {
		if (n >= 2 && !strcmp(b, "front"))
			cam_gc030a_stream(z);
		else
			cam_gc2355_stream(z, n >= 2 ? num(b) : 1);
	} else if (!strcmp(a, "cap")) {
		cam_capture(z, num(b), x, y ? y : 10, w);
	} else if (!strcmp(a, "dump")) {
		dump(z);
	} else {
		say(z, "неизвестная команда: %s\n", a);
	}
}

static ssize_t cmd_write(struct file *f, const char __user *ubuf, size_t len, loff_t *pos)
{
	struct zcam *z = Z;
	char *line;

	if (len > 200)
		return -EINVAL;
	line = memdup_user_nul(ubuf, len);
	if (IS_ERR(line))
		return PTR_ERR(line);
	mutex_lock(&z->lock);
	do_cmd(z, strim(line));
	mutex_unlock(&z->lock);
	kfree(line);
	return len;
}

static const struct file_operations cmd_fops = {
	.owner = THIS_MODULE,
	.write = cmd_write,
	.llseek = noop_llseek,
};

static ssize_t out_read(struct file *f, char __user *ubuf, size_t len, loff_t *pos)
{
	return simple_read_from_buffer(ubuf, len, pos, Z->out, Z->outlen);
}

static ssize_t frame_read(struct file *f, char __user *ubuf, size_t len, loff_t *pos)
{
	if (!Z || !Z->frame)
		return 0;
	return simple_read_from_buffer(ubuf, len, pos, Z->frame, Z->frame_len);
}

static const struct file_operations frame_fops = {
	.owner = THIS_MODULE,
	.read = frame_read,
	.llseek = default_llseek,
};

static const struct file_operations out_fops = {
	.owner = THIS_MODULE,
	.read = out_read,
	.llseek = default_llseek,
};

static int zcam_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *bus;
	struct zcam *z;

	z = devm_kzalloc(dev, sizeof(*z), GFP_KERNEL);
	if (!z)
		return -ENOMEM;
	z->dev = dev;
	mutex_init(&z->lock);

	z->vcamd = devm_regulator_get(dev, "vcamd");
	z->vcama = devm_regulator_get(dev, "vcama");
	z->vcamio = devm_regulator_get(dev, "vcamio");
	z->vcamaf = devm_regulator_get(dev, "vcamaf");
	if (IS_ERR(z->vcamd) || IS_ERR(z->vcama) || IS_ERR(z->vcamio) || IS_ERR(z->vcamaf))
		return dev_err_probe(dev, -EPROBE_DEFER, "нет регуляторов камер\n");

	z->main_rst = devm_gpiod_get(dev, "main-rst", GPIOD_ASIS);
	z->main_pdn = devm_gpiod_get(dev, "main-pdn", GPIOD_ASIS);
	z->front_rst = devm_gpiod_get(dev, "front-rst", GPIOD_ASIS);
	z->front_pdn = devm_gpiod_get(dev, "front-pdn", GPIOD_ASIS);
	if (IS_ERR(z->main_rst) || IS_ERR(z->main_pdn) || IS_ERR(z->front_rst) || IS_ERR(z->front_pdn))
		return dev_err_probe(dev, -EPROBE_DEFER, "нет gpio камер\n");

	bus = of_parse_phandle(dev->of_node, "i2c-bus", 0);
	z->adap = bus ? of_find_i2c_adapter_by_node(bus) : NULL;
	of_node_put(bus);
	if (!z->adap)
		return dev_err_probe(dev, -EPROBE_DEFER, "нет шины I2C камер\n");

	z->spm = devm_ioremap(dev, SPM_BASE, 0x1000);
	z->img = devm_ioremap(dev, IMGSYS_BASE, 0x1000);
	z->top = devm_ioremap(dev, TOPCKGEN_BASE, 0x1000);
	z->seninf = devm_ioremap(dev, SENINF_BASE, 0x1000);
	z->pin = devm_ioremap(dev, PINMUX_BASE, 0x1000);
	z->ana = devm_ioremap(dev, MIPIRX_ANA_BASE, 0x1000 + 0x1000);
	z->mcfg = devm_ioremap(dev, MIPIRX_CFG_BASE, 0x1000);
	z->isp = devm_ioremap(dev, ISP_BASE, 0x1000);
	if (!z->spm || !z->img || !z->top || !z->seninf || !z->pin || !z->ana || !z->mcfg || !z->isp)
		return -ENOMEM;

	z->dir = debugfs_create_dir("zh960-cam", NULL);
	debugfs_create_file("cmd", 0200, z->dir, NULL, &cmd_fops);
	debugfs_create_file("out", 0444, z->dir, NULL, &out_fops);
	debugfs_create_file("frame", 0400, z->dir, NULL, &frame_fops);
	Z = z;
	platform_set_drvdata(pdev, z);
	dev_info(dev, "bring-up пульт готов: /sys/kernel/debug/zh960-cam/{cmd,out}\n");
	return 0;
}

static void zcam_remove(struct platform_device *pdev)
{
	struct zcam *z = platform_get_drvdata(pdev);

	cam_off(z);
	if (z->frame)
		dma_free_coherent(z->dev, z->frame_size, z->frame, z->frame_dma);
	debugfs_remove_recursive(z->dir);
	i2c_put_adapter(z->adap);
	Z = NULL;
}

static const struct of_device_id zcam_of[] = {
	{ .compatible = "jlinksz,zh960-cam-bringup" },
	{ }
};
MODULE_DEVICE_TABLE(of, zcam_of);

static struct platform_driver zcam_drv = {
	.probe = zcam_probe,
	.remove = zcam_remove,
	.driver = {
		.name = "zh960-cam-bringup",
		.of_match_table = zcam_of,
	},
};
module_platform_driver(zcam_drv);

MODULE_DESCRIPTION("ZH960 camera bring-up console");
MODULE_LICENSE("GPL");
