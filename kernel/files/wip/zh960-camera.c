// SPDX-License-Identifier: GPL-2.0
/*
 * Камеры ZH960 (MT6582): драйвер захвата V4L2 (тыловая GC2355 1600x1200, фронтальная GC030A 640x480).
 *
 * Железный путь — тот же, что проверен в zh960-cam-bringup.c: домен ISP (SPM, SRAM 4 банка) -> затворы IMGSYS -> MCLK ->
 * питание сенсора -> MIPI CSI-2 -> SENINF1 -> TG1 -> PAK -> IMGO в когерентный буфер (RAW10, биты подряд, BGGR).
 * Поверх: два видеоузла (/dev/video0 — тыловая, /dev/video1 — фронтальная; одновременно работает только один), vb2 (MMAP/DMABUF/read), форматы
 *   YUYV и RGB24 (половинное разрешение, программный ISP: дебайер 2x2, баланс белого «серый мир», гамма, AE)
 *   SBGGR10 (16 бит на пиксель, полное разрешение, сырые данные).
 * Питание/поток сенсора включаются на STREAMON, выключаются на STREAMOFF.
 * Загружать ВМЕСТО zh960-cam-bringup (оба привязываются к одному узлу DT jlinksz,zh960-cam-bringup).
 */
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/kthread.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/workqueue.h>

#include <asm/neon.h>

#include <media/v4l2-common.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-event.h>
#include <media/v4l2-fh.h>
#include <media/v4l2-ioctl.h>
#include <media/videobuf2-v4l2.h>
#include <media/videobuf2-vmalloc.h>

#include "gc2355-regs.h"
#include "gc030a-regs.h"
#include "zh960-camera-neon.h"

static int lanes = 2;
module_param(lanes, int, 0644);
MODULE_PARM_DESC(lanes, "линии MIPI тыловой камеры (GC2355): 1 или 2");
/* регистр 0xf8 (множитель PLL) GC2355: 0x06 — период кадра 75 мс, 0x09 — 52 мс (замер 2026-12-24, тест-паттерн без искажений) */
static int main_pll = 0x09;
module_param(main_pll, int, 0644);
MODULE_PARM_DESC(main_pll, "множитель PLL тыловой камеры (регистр 0xf8)");
static int front_pll = 0x07;
module_param(front_pll, int, 0644);
MODULE_PARM_DESC(front_pll, "множитель PLL фронтальной камеры GC030A (регистр 0xf8): 0x05 — 20 к/с, 0x07 — 27 к/с");
static int threads = 4;
module_param(threads, int, 0644);
MODULE_PARM_DESC(threads, "на сколько ядер делить обработку кадра (1..4)");
static bool neon = true;
module_param(neon, bool, 0644);
MODULE_PARM_DESC(neon, "обработка кадра на NEON (0 — прежний скалярный путь, для сравнения)");

static int testpattern;
module_param(testpattern, int, 0644);
MODULE_PARM_DESC(testpattern, "1: вместо кадра сенсора подставлять цветные полосы (проверка тракта YUV/HAL/приложения при тёмной сцене)");
static bool zdebug;
module_param_named(debug, zdebug, bool, 0644);
MODULE_PARM_DESC(debug, "печатать состояние AE");

#define say(z, ...)	dev_dbg((z)->dev, __VA_ARGS__)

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

struct zinput {
	const char *name;
	u32 w, h, stride;	/* размер сенсора, байт в строке IMGO (RAW10 «подряд», кратно 16) */
	u16 i2c;
	bool front;
	u32 emax;		/* предел выдержки в строках */
	u8 pr, pg1, pg2, pb;	/* индекс R/G/G/B в квадрате 2x2 (0=лев-верх,1=пр-верх,2=лев-низ,3=пр-низ) */
};

static const struct zinput inputs[2] = {
	{ "Back GC2355", 1600, 1200, 2000, MAIN_I2C_ADDR, false, 1200, 3, 1, 2, 0 },
	{ "Front GC030A", 640, 480, 800, FRONT_I2C_ADDR, true, 480, 3, 1, 2, 0 },
};

struct zbuf {
	struct vb2_v4l2_buffer vb;
	struct list_head list;
};

struct zcam {
	struct device *dev;
	struct regulator *vcamd, *vcama, *vcamio, *vcamaf;
	struct gpio_desc *main_rst, *main_pdn, *front_rst, *front_pdn;
	struct i2c_adapter *adap;
	void __iomem *spm, *img, *top, *seninf, *pin, *ana, *mcfg, *isp;
	bool rails_on, pwr_on, mclk_on;

	struct v4l2_device v4l2_dev;
	struct video_device vdev;
	struct vb2_queue vq;
	struct v4l2_ctrl_handler hdl;
	struct mutex lock;		/* ioctl / очередь */
	struct mutex hw;		/* сенсор и состояние AE */
	spinlock_t qlock;
	struct list_head bufs;
	wait_queue_head_t wq;
	struct task_struct *thr;
	struct mutex *busy;		/* общий: железо занято одним из узлов */

	unsigned int input;		/* какая камера (inputs[]) у этого узла */
	u32 pixfmt;
	bool streaming;
	bool full;			/* YUYV/RGB24 в полном разрешении сенсора (иначе половинное) */

	void *raw;			/* когерентный буфер IMGO */
	dma_addr_t raw_dma;
	size_t raw_size;
	bool raw_cached;		/* буфер IMGO — кэшируемый (dma_alloc_noncoherent), иначе когерентный + копия */
	u8 *scratch;			/* кэшируемая копия кадра для обработки */
	u8 *line;
	u32 seq;

	/* управление */
	bool ae, awb, hflip, vflip;
	u32 exp, gain, ag, dg;		/* выдержка (строки), общее усиление x64, аналоговый индекс, цифровое x64 */
	u32 wr, wb;			/* баланс белого x256 */
	u8 gamma[1024];
	ktime_t t_prev;
};

#define AE_TARGET	170
#define ZW(z)	((z)->full ? inputs[(z)->input].w : 0)
static const u32 ag_tab[4] = { 64, 91, 128, 181 };	/* 0xb6: оценка, цикл AE сам исправляет ошибку */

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
static int cam_gc030a_stream(struct zcam *z)
{
	size_t i;
	int ret = 0;

	for (i = 0; i < ARRAY_SIZE(gc030a_init) && !ret; i++) {
		if (gc030a_init[i].reg < 0)
			msleep(gc030a_init[i].val);
		else
			ret = i2c_wr(z, FRONT_I2C_ADDR, gc030a_init[i].reg, gc030a_init[i].reg == 0xf8 ? front_pll : gc030a_init[i].val);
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
			ret = i2c_wr(z, MAIN_I2C_ADDR, r, r == 0xf8 ? main_pll : v);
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
 * Захват. Прежний режим — однократный (TG single-shot с полным сбросом на каждый кадр) стоил два периода кадра задержки на кадр
 * (≈240 мс на тыловой, ≈180 мс на фронтальной) и не давал совместить захват с обработкой. Теперь TG работает непрерывно:
 * настройка делается один раз при старте потока (cam_stream_setup), а на каждый кадр — cam_wait_frame: ждём «кадр записан»,
 * сразу копируем сырой буфер (DMA продолжает писать следующий кадр построчно, копирование быстрее записи) и обрабатываем копию.
 * single=1 (параметр модуля) возвращает прежний однократный режим.
 */
static bool single;
module_param(single, bool, 0644);
MODULE_PARM_DESC(single, "однократный захват кадра (старый режим)");

static void cam_stream_setup(struct zcam *z)
{
	const struct zinput *in = &inputs[z->input];
	void __iomem *I = z->isp;

	if (z->raw_cached)
		dma_sync_single_for_device(z->dev, z->raw_dma, z->raw_size, DMA_FROM_DEVICE);
	writel(0x0001ffff, I + CAM_CTL_CLK_EN);
	writel(0, I + CAM_TG_VF_CON);
	writel(readl(I + CAM_CTL_INT_STATUS), I + CAM_CTL_INT_STATUS);
	writel(1, I + CAM_CTL_SW_CTL);
	udelay(10);
	writel(0, I + CAM_CTL_SW_CTL);
	udelay(10);

	/* SENINF1 -> TG: MUX_EN, FIFO push/flush, VSYNC_POL=1 (для CSI-2 обязательно), HSYNC_POL=0 */
	rmw(z->seninf + SENINF_TOP_CTRL, 0, 0xc00);
	writel((readl(z->seninf + SENINF1_CTRL) & 0x7f) | 0x80000000 | (0x1b << 22) | (0x1f << 16) | 0x200,
	       z->seninf + SENINF1_CTRL);
	writel(0x1, I + CAM_TG_SEN_MODE);
	writel(0x5, I + CAM_TG_SEN_MODE);
	writel(readl(I + CAM_TG_PATH_CFG) & ~3u, I + CAM_TG_PATH_CFG);
	writel((in->w << 16) | 0, I + CAM_TG_SEN_GRAB_PXL);
	writel((in->h << 16) | 0, I + CAM_TG_SEN_GRAB_LIN);
	writel(0x7ff00, I + CAM_CTL_FMT_SEL_CLR);
	writel((1 << 16) | 0x1100, I + CAM_CTL_FMT_SEL_SET);		/* RAW10 */
	writel(BIT(6) | BIT(4), I + CAM_CTL_SEL_SET);

	writel(z->raw_dma, I + CAM_IMGO_BASE_ADDR);
	writel(0, I + CAM_IMGO_OFST_ADDR);
	writel(in->stride - 1, I + CAM_IMGO_XSIZE);
	writel(in->h - 1, I + CAM_IMGO_YSIZE);
	writel(in->stride, I + CAM_IMGO_STRIDE);
	writel(0x08141450, I + CAM_IMGO_CON);
	writel(0x00141400, I + CAM_IMGO_CON2);
	writel(0, I + CAM_IMGO_CROP);

	writel(BIT(0) | BIT(12), I + CAM_CTL_EN1_SET);
	writel(BIT(0), I + CAM_CTL_DMA_EN_SET);
	writel(0x3fffffff, I + CAM_CTL_INT_EN);

	if (single)
		return;
	writel(0x1000, I + CAM_TG_VF_CON);
	writel(0x1000 | BIT(0), I + CAM_TG_VF_CON);	/* без SINGLE_MODE (бит 1): кадры идут подряд */
}

static void cam_stream_stop(struct zcam *z)
{
	void __iomem *I = z->isp;

	writel(0, I + CAM_TG_VF_CON);
	writel(BIT(0), I + CAM_CTL_DMA_EN_CLR);
}

/* ждать следующий целиком записанный кадр; копия в scratch (у cached raw) делается здесь же, пока DMA пишет следующий */
static int cam_wait_frame(struct zcam *z)
{
	const struct zinput *in = &inputs[z->input];
	void __iomem *I = z->isp;
	u32 st = 0, i;

	if (single) {
		cam_stream_setup(z);
		writel(0x1000 | BIT(1), I + CAM_TG_VF_CON);
		writel(0x1000 | BIT(1) | BIT(0), I + CAM_TG_VF_CON);
	} else {
		writel(readl(I + CAM_CTL_INT_STATUS), I + CAM_CTL_INT_STATUS);
	}
	for (i = 0; i < 800; i++) {		/* до ~0,8 с */
		st = readl(I + CAM_CTL_INT_STATUS);
		if (st & BIT(28))		/* FBC_IMG_DONE: DMA записал кадр */
			break;
		usleep_range(500, 800);
	}
	if (!(st & BIT(28)))
		return -ETIMEDOUT;
	if (z->raw_cached) {
		dma_sync_single_for_cpu(z->dev, z->raw_dma, z->raw_size, DMA_FROM_DEVICE);
		memcpy(z->scratch, z->raw, (size_t)in->stride * in->h);
	}
	return 0;
}

/* ---------- сенсор: выдержка и усиление ---------- */
static void gain_split(u32 G, u32 *ag, u32 *dg)
{
	int a;

	G = clamp(G, 64u, 64u * 22);
	for (a = 3; a > 0 && ag_tab[a] > G; a--)
		;
	*ag = a;
	*dg = clamp((u32)div_u64((u64)G * 64, ag_tab[a]), 64u, 511u);
}

static void sens_apply(struct zcam *z)
{
	u16 a = inputs[z->input].i2c;

	i2c_wr(z, a, 0x03, z->exp >> 8);
	i2c_wr(z, a, 0x04, z->exp & 0xff);
	i2c_wr(z, a, 0xb6, z->ag);
	i2c_wr(z, a, 0xb1, z->dg >> 6);
	i2c_wr(z, a, 0xb2, (z->dg & 63) << 2);
}

/* потолок автоэкспозиции: выдержка длиннее кадра сенсора растягивает период (кадр GC2355 — 1250 строк) */
static uint fps_emax[2] = { 1240, 800 };
module_param_array(fps_emax, uint, NULL, 0644);
MODULE_PARM_DESC(fps_emax, "потолок выдержки автоэкспозиции, строки: тыловая,фронтальная");

/* want = выдержка*усиление (строки x64): сперва выдержка до предела, потом усиление */
static void sens_dist(struct zcam *z, u64 want)
{
	u32 emax = min(inputs[z->input].emax, fps_emax[z->input]), G;

	if (want <= (u64)emax * 64) {
		z->exp = max_t(u32, div_u64(want, 64), 1);
		G = 64;
	} else {
		z->exp = emax;
		G = clamp_t(u64, div_u64(want, emax), 64, 64 * 22);
	}
	gain_split(G, &z->ag, &z->dg);
	z->gain = div_u64((u64)ag_tab[z->ag] * z->dg, 64);
	sens_apply(z);
}

/* ---------- программный ISP ---------- */
static inline u32 px10(const u8 *l, u32 i)
{
	u32 bit = i * 10;
	const u8 *p = l + (bit >> 3);

	return (((u32)p[0] | ((u32)p[1] << 8)) >> (bit & 7)) & 0x3ff;
}

static void blk_get(const struct zinput *in, const u8 *src, u32 bx, u32 by, u32 *r, u32 *g, u32 *b)
{
	const u8 *l0 = src + (size_t)(2 * by) * in->stride, *l1 = l0 + in->stride;
	u32 p[4];

	p[0] = px10(l0, 2 * bx);
	p[1] = px10(l0, 2 * bx + 1);
	p[2] = px10(l1, 2 * bx);
	p[3] = px10(l1, 2 * bx + 1);
	*r = p[in->pr];
	*g = (p[in->pg1] + p[in->pg2]) >> 1;
	*b = p[in->pb];
}

static void frame_stats(struct zcam *z, u32 *mr, u32 *mg, u32 *mb)
{
	const struct zinput *in = &inputs[z->input];
	u64 sr = 0, sg = 0, sb = 0;
	u32 n = 0, bx, by, r, g, b;

	for (by = 4; by < in->h / 2; by += 8)
		for (bx = 4; bx < in->w / 2; bx += 8) {
			blk_get(in, z->scratch, bx, by, &r, &g, &b);
			sr += r;
			sg += g;
			sb += b;
			n++;
		}
	*mr = div_u64(sr, n);
	*mg = div_u64(sg, n);
	*mb = div_u64(sb, n);
}

static void awb_update(struct zcam *z, u32 mr, u32 mg, u32 mb)
{
	u32 gr, gb;

	if (!z->awb) {
		z->wr = z->wb = 256;
		return;
	}
	gr = clamp(mr ? (mg * 256) / mr : 1024, 64u, 1024u);
	gb = clamp(mb ? (mg * 256) / mb : 1024, 64u, 1024u);
	z->wr = (z->wr * 3 + gr) / 4;
	z->wb = (z->wb * 3 + gb) / 4;
}

static void ae_update(struct zcam *z, u32 mean)
{
	int s;
	u64 want;

	if (!z->ae)
		return;
	if (mean + AE_TARGET / 8 >= AE_TARGET && mean <= AE_TARGET + AE_TARGET / 8)
		return;
	s = mean ? clamp((int)(AE_TARGET * 256 / mean), 96, 768) : 768;
	s = 256 + (s - 256) * 3 / 4;
	want = (u64)z->exp * z->gain * s;
	sens_dist(z, want >> 8);
	if (zdebug)
		dev_info(z->dev, "AE: среднее %u -> выдержка %u, усиление x64 %u (ag %u dg %u)\n", mean, z->exp, z->gain, z->ag, z->dg);
}

/* строка RAW10 «биты подряд» -> u16[w]; 4 пикселя = 5 байт */
static void unpack_line(const u8 *l, u16 *o, u32 w)
{
	u32 x;

	for (x = 0; x < w; x += 4, l += 5) {
		u64 v = get_unaligned_le32(l) | ((u64)l[4] << 32);

		o[x] = v & 0x3ff;
		o[x + 1] = (v >> 10) & 0x3ff;
		o[x + 2] = (v >> 20) & 0x3ff;
		o[x + 3] = (v >> 30) & 0x3ff;
	}
}

/* один пиксель в строку вывода (RGB24 или YUYV: пары, U/V усредняются) */
static inline u8 *put_px(struct zcam *z, u8 *o, u32 x, u32 r, u32 g, u32 b, u32 *u0, u32 *v0)
{
	u32 y8, u, v;

	r = z->gamma[min(1023u, (r * z->wr) >> 8)];
	g = z->gamma[min(1023u, g)];
	b = z->gamma[min(1023u, (b * z->wb) >> 8)];
	if (z->pixfmt == V4L2_PIX_FMT_RGB24) {
		*o++ = r;
		*o++ = g;
		*o++ = b;
		return o;
	}
	y8 = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
	u = ((-38 * (int)r - 74 * (int)g + 112 * (int)b + 128) >> 8) + 128;
	v = ((112 * (int)r - 94 * (int)g - 18 * (int)b + 128) >> 8) + 128;
	if (!(x & 1)) {
		o[0] = y8;
		o[1] = u;
		*u0 = u;
		*v0 = v;
	} else {
		o[0] = y8;
		o[-1] = (u + *u0) >> 1;
		o[1] = (v + *v0) >> 1;
	}
	return o + 2;
}

/* полное разрешение: каждому пикселю — свои R/G/B из соседей 3x3 (билинейный дебайер) */
static void convert_full(struct zcam *z, void *dst)
{
	const struct zinput *in = &inputs[z->input];
	u32 W = in->w, H = in->h, x, y, u0 = 0, v0 = 0, rpr = in->pr >> 1;
	u16 *row[3] = { (u16 *)z->line, (u16 *)z->line + W, (u16 *)z->line + 2 * W };
	u8 *o8 = z->line + 6 * W, *out = dst;
	size_t bpp = z->pixfmt == V4L2_PIX_FMT_RGB24 ? 3 : 2;

	for (y = 0; y < H; y++) {
		u32 yu = y ? y - 1 : y + 1, yd = y + 1 < H ? y + 1 : y - 1;
		const u16 *m, *u, *d;
		u8 *o = o8;

		unpack_line(z->scratch + (size_t)yu * in->stride, row[0], W);
		unpack_line(z->scratch + (size_t)y * in->stride, row[1], W);
		unpack_line(z->scratch + (size_t)yd * in->stride, row[2], W);
		u = row[0];
		m = row[1];
		d = row[2];
		for (x = 0; x < W; x++) {
			u32 xl = x ? x - 1 : x + 1, xr = x + 1 < W ? x + 1 : x - 1, idx = ((y & 1) << 1) | (x & 1), r, g, b;

			if (idx == in->pr) {
				r = m[x];
				g = (m[xl] + m[xr] + u[x] + d[x]) >> 2;
				b = (u[xl] + u[xr] + d[xl] + d[xr]) >> 2;
			} else if (idx == in->pb) {
				b = m[x];
				g = (m[xl] + m[xr] + u[x] + d[x]) >> 2;
				r = (u[xl] + u[xr] + d[xl] + d[xr]) >> 2;
			} else {
				u32 hz = (m[xl] + m[xr]) >> 1, vt = (u[x] + d[x]) >> 1;

				g = m[x];
				if ((y & 1) == rpr) {
					r = hz;
					b = vt;
				} else {
					r = vt;
					b = hz;
				}
			}
			o = put_px(z, o, x, r, g, b, &u0, &v0);
		}
		memcpy(out + (size_t)y * W * bpp, o8, W * bpp);
	}
}

struct zband {
	struct work_struct work;
	struct zh960_neon_cfg cfg;
	const u8 *src;
	u8 *out;
	u32 y0, y1, bh, stride, pitch;
	bool vflip;
};

static void band_run(const struct zband *b)
{
	u32 y;

	for (y = b->y0; y < b->y1;) {
		u32 end = min(y + 32, b->y1);	/* вытеснение выключено — порциями */

		kernel_neon_begin();
		for (; y < end; y++) {
			const u8 *src = b->src + (size_t)(2 * (b->vflip ? b->bh - 1 - y : y)) * b->stride;

			zh960_neon_half(src, src + b->stride, b->out + (size_t)y * b->pitch, &b->cfg);
		}
		kernel_neon_end();
	}
}

static void band_work(struct work_struct *work)
{
	band_run(container_of(work, struct zband, work));
}

static void convert_neon(struct zcam *z, u8 *out, u32 pitch, u32 bw, u32 bh, size_t bpp)
{
	const struct zinput *in = &inputs[z->input];
	struct zband band[4];
	int i, n = clamp(threads, 1, 4);

	for (i = 0; i < n; i++) {
		band[i] = (struct zband){
			.cfg = { .bw = bw, .wr = z->wr, .wb = z->wb, .pr = in->pr, .pg1 = in->pg1, .pg2 = in->pg2, .pb = in->pb,
				 .hflip = z->hflip, .rgb = z->pixfmt == V4L2_PIX_FMT_RGB24 },
			.src = z->scratch, .out = out, .y0 = bh * i / n, .y1 = bh * (i + 1) / n, .bh = bh,
			.stride = in->stride, .pitch = pitch, .vflip = z->vflip,
		};
		if (i) {
			INIT_WORK_ONSTACK(&band[i].work, band_work);
			queue_work(system_unbound_wq, &band[i].work);
		}
	}
	band_run(&band[0]);
	for (i = 1; i < n; i++) {
		flush_work(&band[i].work);
		destroy_work_on_stack(&band[i].work);
	}
}

static void convert(struct zcam *z, void *dst, u32 w, u32 h)
{
	const struct zinput *in = &inputs[z->input];
	u32 bw = in->w / 2, bh = in->h / 2, x, y, u0 = 0, v0 = 0;
	u8 *out = dst;
	u16 *l0 = (u16 *)z->line, *l1 = l0 + in->w;
	u8 *o8 = z->line + 4 * in->w;
	size_t bpp = z->pixfmt == V4L2_PIX_FMT_RGB24 ? 3 : 2;

	if (z->pixfmt == V4L2_PIX_FMT_SBGGR10) {
		for (y = 0; y < in->h; y++) {
			unpack_line(z->scratch + (size_t)y * in->stride, l0, in->w);
			memcpy(out + (size_t)y * in->w * 2, l0, in->w * 2);	/* little-endian хост */
		}
		return;
	}
	if (w == in->w) {
		convert_full(z, dst);
		return;
	}
	if (neon && !(bw & 7)) {
		convert_neon(z, out, w * bpp, bw, bh, bpp);
		return;
	}
	for (y = 0; y < bh; y++) {
		u32 sy = z->vflip ? bh - 1 - y : y;
		u8 *o = o8;

		unpack_line(z->scratch + (size_t)(2 * sy) * in->stride, l0, in->w);
		unpack_line(z->scratch + (size_t)(2 * sy + 1) * in->stride, l1, in->w);
		for (x = 0; x < bw; x++) {
			u32 sx = z->hflip ? bw - 1 - x : x, p[4];

			p[0] = l0[2 * sx];
			p[1] = l0[2 * sx + 1];
			p[2] = l1[2 * sx];
			p[3] = l1[2 * sx + 1];
			o = put_px(z, o, x, p[in->pr], (p[in->pg1] + p[in->pg2]) >> 1, p[in->pb], &u0, &v0);
		}
		memcpy(out + (size_t)y * w * bpp, o8, (size_t)bw * bpp);
	}
	(void)h;
}

/* ---------- питание и поток ---------- */
static void zcam_off(struct zcam *z)
{
	gpiod_direction_output(z->main_pdn, 1);
	gpiod_direction_output(z->main_rst, 0);
	gpiod_direction_output(z->front_pdn, 1);
	gpiod_direction_output(z->front_rst, 0);
	cam_mclk(z, false, 0);
	cam_rails(z, false);
	cam_pwr(z, false);
}

static int zcam_on(struct zcam *z)
{
	const struct zinput *in = &inputs[z->input];
	struct gpio_desc *pdn = in->front ? z->front_pdn : z->main_pdn, *rst = in->front ? z->front_rst : z->main_rst;
	u8 hi = 0, lo = 0;
	int ret;

	gpiod_direction_output(z->main_pdn, 1);
	gpiod_direction_output(z->main_rst, 0);
	gpiod_direction_output(z->front_pdn, 1);
	gpiod_direction_output(z->front_rst, 0);

	ret = cam_pwr(z, true);
	if (ret)
		return ret;
	ret = cam_rails(z, true);
	if (ret)
		goto err;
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

	if (i2c_rd(z, in->i2c, 0xf0, &hi) || i2c_rd(z, in->i2c, 0xf1, &lo) ||
	    (in->front ? !(hi == 0x03 && lo == 0x0a) : !(hi == 0x23 && lo == 0x55))) {
		dev_err(z->dev, "%s: сенсор не отвечает (id %02x%02x)\n", in->name, hi, lo);
		ret = -ENODEV;
		goto err;
	}
	cam_csi(z, in->front, in->front ? 1 : clamp(lanes, 1, 2), 0x14);
	ret = in->front ? cam_gc030a_stream(z) : cam_gc2355_stream(z, clamp(lanes, 1, 2));
	if (ret)
		goto err;
	msleep(50);
	return 0;
err:
	zcam_off(z);
	return ret;
}

static void zfmt_fill(struct zcam *z, u32 pixfmt, u32 req_w, struct v4l2_pix_format *p);

/* ---------- поток обработки кадров ---------- */
static bool zcam_has_buf(struct zcam *z)
{
	unsigned long fl;
	bool r;

	spin_lock_irqsave(&z->qlock, fl);
	r = !list_empty(&z->bufs);
	spin_unlock_irqrestore(&z->qlock, fl);
	return r;
}

/* программные цветные полосы в сырой упаковке RAW10 (8 полос: белый, жёлтый, голубой, зелёный, пурпурный, красный, синий, чёрный; внизу — серая шкала) */
static void fake_raw(struct zcam *z)
{
	const struct zinput *in = &inputs[z->input];
	static const u8 bars[8][3] = { {1,1,1}, {1,1,0}, {0,1,1}, {0,1,0}, {1,0,1}, {1,0,0}, {0,0,1}, {0,0,0} };
	u16 *l = (u16 *)z->line;
	u32 x, y;

	for (y = 0; y < in->h; y++) {
		u8 *d = z->scratch + (size_t)y * in->stride;

		for (x = 0; x < in->w; x++) {
			u32 idx = ((y & 1) << 1) | (x & 1), ch = idx == in->pr ? 0 : idx == in->pb ? 2 : 1, bar = x * 8 / in->w;
			u32 v = y * 4 > in->h * 3 ? (x * 1023) / in->w : bars[bar][ch] * 800;

			l[x] = v;
		}
		for (x = 0; x < in->w; x += 4, d += 5) {	/* упаковка 4 пикселя -> 5 байт, биты подряд */
			u64 v = (u64)l[x] | ((u64)l[x + 1] << 10) | ((u64)l[x + 2] << 20) | ((u64)l[x + 3] << 30);

			put_unaligned_le32((u32)v, d);
			d[4] = v >> 32;
		}
	}
}

static int zcam_thread(void *data)
{
	struct zcam *z = data;
	bool armed = false;

	while (!kthread_should_stop()) {
		const struct zinput *in = &inputs[z->input];
		struct zbuf *b;
		struct vb2_buffer *vb;
		unsigned long fl;
		u32 mr, mg, mb, w, h, size;
		ktime_t t0, t1, t2;
		struct v4l2_pix_format pf;
		int err;

		wait_event_interruptible(z->wq, kthread_should_stop() || zcam_has_buf(z));
		if (kthread_should_stop())
			break;
		spin_lock_irqsave(&z->qlock, fl);
		if (list_empty(&z->bufs)) {
			spin_unlock_irqrestore(&z->qlock, fl);
			continue;
		}
		b = list_first_entry(&z->bufs, struct zbuf, list);
		list_del(&b->list);
		spin_unlock_irqrestore(&z->qlock, fl);
		vb = &b->vb.vb2_buf;

		t0 = ktime_get();
		if (!armed && !single) {
			cam_stream_setup(z);
			armed = true;
		}
		err = cam_wait_frame(z);
		t1 = ktime_get();
		if (!err) {
			void *dst = vb2_plane_vaddr(vb, 0);

			if (!z->raw_cached)
				memcpy(z->scratch, z->raw, (size_t)in->stride * in->h);
			if (testpattern)
				fake_raw(z);
			mutex_lock(&z->hw);
			frame_stats(z, &mr, &mg, &mb);
			awb_update(z, mr, mg, mb);
			ae_update(z, mg);
			mutex_unlock(&z->hw);
			zfmt_fill(z, z->pixfmt, ZW(z), &pf);
			w = pf.width;
			h = pf.height;
			size = pf.sizeimage;
			if (dst && vb2_plane_size(vb, 0) >= size) {
				convert(z, dst, w, h);
				vb2_set_plane_payload(vb, 0, size);
			} else {
				err = -EINVAL;
			}
		} else {
			dev_warn_ratelimited(z->dev, "кадр не получен: %d\n", err);
		}
		t2 = ktime_get();
		if (zdebug)
			dev_info(z->dev, "кадр %u: захват %lld мс, обработка %lld мс, интервал %lld мс\n", z->seq, ktime_ms_delta(t1, t0),
				 ktime_ms_delta(t2, t1), ktime_ms_delta(t1, z->t_prev));
		z->t_prev = t1;
		vb->timestamp = ktime_get_ns();
		b->vb.sequence = z->seq++;
		b->vb.field = V4L2_FIELD_NONE;
		vb2_buffer_done(vb, err ? VB2_BUF_STATE_ERROR : VB2_BUF_STATE_DONE);
	}
	cam_stream_stop(z);
	return 0;
}

/* ---------- форматы ---------- */
static const u32 zfmts[] = { V4L2_PIX_FMT_YUYV, V4L2_PIX_FMT_RGB24, V4L2_PIX_FMT_SBGGR10 };

static void zfmt_fill(struct zcam *z, u32 pixfmt, u32 req_w, struct v4l2_pix_format *p)
{
	const struct zinput *in = &inputs[z->input];
	bool raw = pixfmt == V4L2_PIX_FMT_SBGGR10, full;

	if (pixfmt != V4L2_PIX_FMT_RGB24 && !raw)
		pixfmt = V4L2_PIX_FMT_YUYV;
	full = raw || req_w == in->w;
	memset(p, 0, sizeof(*p));
	p->width = full ? in->w : in->w / 2;
	p->height = full ? in->h : in->h / 2;
	p->pixelformat = pixfmt;
	p->field = V4L2_FIELD_NONE;
	p->bytesperline = p->width * (pixfmt == V4L2_PIX_FMT_RGB24 ? 3 : 2);
	p->sizeimage = p->bytesperline * p->height;
	p->colorspace = raw ? V4L2_COLORSPACE_RAW : pixfmt == V4L2_PIX_FMT_RGB24 ? V4L2_COLORSPACE_SRGB : V4L2_COLORSPACE_SMPTE170M;
}

static int zv_querycap(struct file *file, void *priv, struct v4l2_capability *cap)
{
	strscpy(cap->driver, "zh960-camera", sizeof(cap->driver));
	struct zcam *z = video_drvdata(file);

	strscpy(cap->card, inputs[z->input].name, sizeof(cap->card));
	strscpy(cap->bus_info, "platform:zh960-camera", sizeof(cap->bus_info));
	return 0;
}

static int zv_enum_fmt(struct file *file, void *priv, struct v4l2_fmtdesc *f)
{
	if (f->index >= ARRAY_SIZE(zfmts))
		return -EINVAL;
	f->pixelformat = zfmts[f->index];
	return 0;
}

static int zv_g_fmt(struct file *file, void *priv, struct v4l2_format *f)
{
	struct zcam *z = video_drvdata(file);

	zfmt_fill(z, z->pixfmt, ZW(z), &f->fmt.pix);
	return 0;
}

static int zv_try_fmt(struct file *file, void *priv, struct v4l2_format *f)
{
	struct zcam *z = video_drvdata(file);

	zfmt_fill(z, f->fmt.pix.pixelformat, f->fmt.pix.width, &f->fmt.pix);
	return 0;
}

static int zv_s_fmt(struct file *file, void *priv, struct v4l2_format *f)
{
	struct zcam *z = video_drvdata(file);

	if (vb2_is_busy(&z->vq))
		return -EBUSY;
	zfmt_fill(z, f->fmt.pix.pixelformat, f->fmt.pix.width, &f->fmt.pix);
	z->pixfmt = f->fmt.pix.pixelformat;
	z->full = f->fmt.pix.width == inputs[z->input].w;
	return 0;
}

static int zv_enum_framesizes(struct file *file, void *priv, struct v4l2_frmsizeenum *fsize)
{
	struct zcam *z = video_drvdata(file);
	const struct zinput *in = &inputs[z->input];
	bool raw = fsize->pixel_format == V4L2_PIX_FMT_SBGGR10;

	if (fsize->pixel_format != V4L2_PIX_FMT_YUYV && fsize->pixel_format != V4L2_PIX_FMT_RGB24 && !raw)
		return -EINVAL;
	if (fsize->index > (raw ? 0 : 1))
		return -EINVAL;
	fsize->type = V4L2_FRMSIZE_TYPE_DISCRETE;
	fsize->discrete.width = (raw || fsize->index) ? in->w : in->w / 2;
	fsize->discrete.height = (raw || fsize->index) ? in->h : in->h / 2;
	return 0;
}

static int zv_enum_input(struct file *file, void *priv, struct v4l2_input *i)
{
	struct zcam *z = video_drvdata(file);

	if (i->index)
		return -EINVAL;
	strscpy(i->name, inputs[z->input].name, sizeof(i->name));
	i->type = V4L2_INPUT_TYPE_CAMERA;
	return 0;
}

static int zv_g_input(struct file *file, void *priv, unsigned int *i)
{
	*i = 0;
	return 0;
}

static int zv_s_input(struct file *file, void *priv, unsigned int i)
{
	return i ? -EINVAL : 0;
}

/* заявленная частота кадров = измеренная (2026-12-24): половинное разрешение — тыловая 19, фронтальная 27 к/с */
static const u8 zfps_half[2] = { 19, 27 };

static int zv_enum_frameintervals(struct file *file, void *priv, struct v4l2_frmivalenum *fi)
{
	struct zcam *z = video_drvdata(file);
	const struct zinput *in = &inputs[z->input];
	struct v4l2_pix_format p;

	zfmt_fill(z, fi->pixel_format, fi->width, &p);
	if (fi->index || p.pixelformat != fi->pixel_format || p.width != fi->width || p.height != fi->height)
		return -EINVAL;
	fi->type = V4L2_FRMIVAL_TYPE_DISCRETE;
	fi->discrete.numerator = 1;
	fi->discrete.denominator = p.width == in->w ? (in->front ? 4 : 2) : zfps_half[z->input];
	return 0;
}

/* частота кадров по режиму; полное разрешение — тыловая ~2, фронтальная ~4 */
static u32 zfps(struct zcam *z)
{
	return z->full || z->pixfmt == V4L2_PIX_FMT_SBGGR10 ? (inputs[z->input].front ? 4 : 2) : zfps_half[z->input];
}

static int zv_g_parm(struct file *file, void *priv, struct v4l2_streamparm *sp)
{
	struct zcam *z = video_drvdata(file);

	if (sp->type != V4L2_BUF_TYPE_VIDEO_CAPTURE)
		return -EINVAL;
	memset(&sp->parm, 0, sizeof(sp->parm));
	sp->parm.capture.capability = V4L2_CAP_TIMEPERFRAME;
	sp->parm.capture.timeperframe.numerator = 1;
	sp->parm.capture.timeperframe.denominator = zfps(z);
	sp->parm.capture.readbuffers = 2;
	return 0;
}

static const struct v4l2_ioctl_ops zv_ioctl_ops = {
	.vidioc_querycap = zv_querycap,
	.vidioc_enum_fmt_vid_cap = zv_enum_fmt,
	.vidioc_g_fmt_vid_cap = zv_g_fmt,
	.vidioc_s_fmt_vid_cap = zv_s_fmt,
	.vidioc_try_fmt_vid_cap = zv_try_fmt,
	.vidioc_enum_framesizes = zv_enum_framesizes,
	.vidioc_enum_input = zv_enum_input,
	.vidioc_g_input = zv_g_input,
	.vidioc_s_input = zv_s_input,
	.vidioc_enum_frameintervals = zv_enum_frameintervals,
	.vidioc_g_parm = zv_g_parm,
	.vidioc_s_parm = zv_g_parm,
	.vidioc_reqbufs = vb2_ioctl_reqbufs,
	.vidioc_create_bufs = vb2_ioctl_create_bufs,
	.vidioc_prepare_buf = vb2_ioctl_prepare_buf,
	.vidioc_querybuf = vb2_ioctl_querybuf,
	.vidioc_qbuf = vb2_ioctl_qbuf,
	.vidioc_dqbuf = vb2_ioctl_dqbuf,
	.vidioc_expbuf = vb2_ioctl_expbuf,
	.vidioc_streamon = vb2_ioctl_streamon,
	.vidioc_streamoff = vb2_ioctl_streamoff,
	.vidioc_subscribe_event = v4l2_ctrl_subscribe_event,
	.vidioc_unsubscribe_event = v4l2_event_unsubscribe,
};

static const struct v4l2_file_operations zv_fops = {
	.owner = THIS_MODULE,
	.open = v4l2_fh_open,
	.release = vb2_fop_release,
	.read = vb2_fop_read,
	.poll = vb2_fop_poll,
	.unlocked_ioctl = video_ioctl2,
	.mmap = vb2_fop_mmap,
};

/* ---------- vb2 ---------- */
static int zq_queue_setup(struct vb2_queue *q, unsigned int *nbuf, unsigned int *nplanes, unsigned int sizes[],
			  struct device *alloc_devs[])
{
	struct zcam *z = vb2_get_drv_priv(q);
	struct v4l2_pix_format p;

	zfmt_fill(z, z->pixfmt, ZW(z), &p);
	if (*nplanes)
		return sizes[0] < p.sizeimage ? -EINVAL : 0;
	*nplanes = 1;
	sizes[0] = p.sizeimage;
	return 0;
}

static int zq_buf_prepare(struct vb2_buffer *vb)
{
	struct zcam *z = vb2_get_drv_priv(vb->vb2_queue);
	struct v4l2_pix_format p;

	zfmt_fill(z, z->pixfmt, ZW(z), &p);
	if (vb2_plane_size(vb, 0) < p.sizeimage)
		return -EINVAL;
	vb2_set_plane_payload(vb, 0, p.sizeimage);
	return 0;
}

static void zq_buf_queue(struct vb2_buffer *vb)
{
	struct zcam *z = vb2_get_drv_priv(vb->vb2_queue);
	struct zbuf *b = container_of(to_vb2_v4l2_buffer(vb), struct zbuf, vb);
	unsigned long fl;

	spin_lock_irqsave(&z->qlock, fl);
	list_add_tail(&b->list, &z->bufs);
	spin_unlock_irqrestore(&z->qlock, fl);
	wake_up(&z->wq);
}

static void zq_return_all(struct zcam *z, enum vb2_buffer_state st)
{
	struct zbuf *b, *n;
	unsigned long fl;
	LIST_HEAD(tmp);

	spin_lock_irqsave(&z->qlock, fl);
	list_splice_init(&z->bufs, &tmp);
	spin_unlock_irqrestore(&z->qlock, fl);
	list_for_each_entry_safe(b, n, &tmp, list) {
		list_del(&b->list);
		vb2_buffer_done(&b->vb.vb2_buf, st);
	}
}

static void zcam_free_buffers(struct zcam *z)
{
	if (z->raw && z->raw_cached)
		dma_free_noncoherent(z->dev, z->raw_size, z->raw, z->raw_dma, DMA_FROM_DEVICE);
	else if (z->raw)
		dma_free_coherent(z->dev, z->raw_size, z->raw, z->raw_dma);
	vfree(z->scratch);
	z->raw = NULL;
	z->scratch = NULL;
	kfree(z->line);
	z->line = NULL;
}

static int zq_start_streaming(struct vb2_queue *q, unsigned int count)
{
	struct zcam *z = vb2_get_drv_priv(q);
	const struct zinput *in = &inputs[z->input];
	int ret;

	if (!mutex_trylock(z->busy))
		return -EBUSY;
	z->raw_size = (size_t)in->stride * in->h;
	z->raw = dma_alloc_noncoherent(z->dev, z->raw_size, &z->raw_dma, DMA_FROM_DEVICE, GFP_KERNEL);
	z->raw_cached = !!z->raw;
	if (!z->raw)
		z->raw = dma_alloc_coherent(z->dev, z->raw_size, &z->raw_dma, GFP_KERNEL);
	z->scratch = vmalloc(z->raw_size + 16);	/* запас: NEON читает чуть дальше строки */
	z->line = kmalloc(16384, GFP_KERNEL);
	if (!z->raw || !z->scratch || !z->line) {
		ret = -ENOMEM;
		goto err_mem;
	}
	ret = zcam_on(z);
	if (ret)
		goto err_mem;
	mutex_lock(&z->hw);
	z->wr = z->wb = 256;
	sens_dist(z, (u64)z->exp * z->gain);
	mutex_unlock(&z->hw);
	z->seq = 0;
	z->streaming = true;
	z->thr = kthread_run(zcam_thread, z, "zh960-camera");
	if (IS_ERR(z->thr)) {
		ret = PTR_ERR(z->thr);
		z->thr = NULL;
		z->streaming = false;
		zcam_off(z);
		goto err_mem;
	}
	return 0;
err_mem:
	zcam_free_buffers(z);
	zq_return_all(z, VB2_BUF_STATE_QUEUED);
	mutex_unlock(z->busy);
	return ret;
}

static void zq_stop_streaming(struct vb2_queue *q)
{
	struct zcam *z = vb2_get_drv_priv(q);

	if (z->thr)
		kthread_stop(z->thr);
	z->thr = NULL;
	z->streaming = false;
	zq_return_all(z, VB2_BUF_STATE_ERROR);
	zcam_off(z);
	zcam_free_buffers(z);
	mutex_unlock(z->busy);
}

static const struct vb2_ops zq_ops = {
	.queue_setup = zq_queue_setup,
	.buf_prepare = zq_buf_prepare,
	.buf_queue = zq_buf_queue,
	.start_streaming = zq_start_streaming,
	.stop_streaming = zq_stop_streaming,
};

/* ---------- управление ---------- */
static int zc_s_ctrl(struct v4l2_ctrl *c)
{
	struct zcam *z = container_of(c->handler, struct zcam, hdl);
	u32 emax = inputs[z->input].emax;

	mutex_lock(&z->hw);
	switch (c->id) {
	case V4L2_CID_AUTOGAIN:
		z->ae = c->val;
		break;
	case V4L2_CID_EXPOSURE:
		z->exp = min_t(u32, c->val, emax);
		gain_split(z->gain, &z->ag, &z->dg);
		if (z->streaming)
			sens_apply(z);
		break;
	case V4L2_CID_GAIN:
		z->gain = c->val;
		gain_split(z->gain, &z->ag, &z->dg);
		if (z->streaming)
			sens_apply(z);
		break;
	case V4L2_CID_AUTO_WHITE_BALANCE:
		z->awb = c->val;
		break;
	case V4L2_CID_HFLIP:
		z->hflip = c->val;
		break;
	case V4L2_CID_VFLIP:
		z->vflip = c->val;
		break;
	}
	mutex_unlock(&z->hw);
	return 0;
}

static const struct v4l2_ctrl_ops zc_ops = { .s_ctrl = zc_s_ctrl };

/* ---------- platform ---------- */
struct zdrv {
	struct zcam z[2];
	struct mutex busy;
};

static void zcam_node_free(struct zcam *z)
{
	video_unregister_device(&z->vdev);
	v4l2_ctrl_handler_free(&z->hdl);
	v4l2_device_unregister(&z->v4l2_dev);
}

static int zcam_node_init(struct zcam *z, unsigned int idx, struct mutex *busy)
{
	struct device *dev = z->dev;
	int ret, i;

	mutex_init(&z->lock);
	mutex_init(&z->hw);
	spin_lock_init(&z->qlock);
	INIT_LIST_HEAD(&z->bufs);
	init_waitqueue_head(&z->wq);
	z->busy = busy;
	z->input = idx;

	/* гамма ~2,0: 10 бит линейно -> 8 бит, те же отрезки, что и в NEON */
	for (i = 0; i < 1024; i++) {
		u32 k, y = 255;

		for (k = 0; k < ZH960_GAMMA_SEGS; k++)
			y = min_t(u32, y, zh960_gamma_seg[k][1] + ((i * 32 * zh960_gamma_seg[k][0] * 2 + 32768) >> 16));
		z->gamma[i] = y;
	}
	z->ae = z->awb = true;
	z->exp = 400;
	z->gain = 64;
	z->wr = z->wb = 256;
	z->pixfmt = V4L2_PIX_FMT_YUYV;

	ret = v4l2_device_register(dev, &z->v4l2_dev);
	if (ret)
		return ret;

	v4l2_ctrl_handler_init(&z->hdl, 6);
	v4l2_ctrl_new_std(&z->hdl, &zc_ops, V4L2_CID_AUTOGAIN, 0, 1, 1, 1);
	v4l2_ctrl_new_std(&z->hdl, &zc_ops, V4L2_CID_EXPOSURE, 1, 1200, 1, 400);
	v4l2_ctrl_new_std(&z->hdl, &zc_ops, V4L2_CID_GAIN, 64, 1400, 1, 64);
	v4l2_ctrl_new_std(&z->hdl, &zc_ops, V4L2_CID_AUTO_WHITE_BALANCE, 0, 1, 1, 1);
	v4l2_ctrl_new_std(&z->hdl, &zc_ops, V4L2_CID_HFLIP, 0, 1, 1, 0);
	v4l2_ctrl_new_std(&z->hdl, &zc_ops, V4L2_CID_VFLIP, 0, 1, 1, 0);
	if (z->hdl.error) {
		ret = z->hdl.error;
		goto err_ctrl;
	}
	z->v4l2_dev.ctrl_handler = &z->hdl;

	z->vq.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	z->vq.io_modes = VB2_MMAP | VB2_DMABUF | VB2_READ;
	z->vq.drv_priv = z;
	z->vq.buf_struct_size = sizeof(struct zbuf);
	z->vq.ops = &zq_ops;
	z->vq.mem_ops = &vb2_vmalloc_memops;	/* кадр пишет CPU: кэшируемые буферы, userspace читает быстро */
	z->vq.timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	z->vq.min_queued_buffers = 1;
	z->vq.lock = &z->lock;
	z->vq.dev = dev;
	ret = vb2_queue_init(&z->vq);
	if (ret)
		goto err_ctrl;

	snprintf(z->vdev.name, sizeof(z->vdev.name), "zh960-camera-%s", idx ? "front" : "back");
	z->vdev.v4l2_dev = &z->v4l2_dev;
	z->vdev.fops = &zv_fops;
	z->vdev.ioctl_ops = &zv_ioctl_ops;
	z->vdev.release = video_device_release_empty;
	z->vdev.queue = &z->vq;
	z->vdev.lock = &z->lock;
	z->vdev.ctrl_handler = &z->hdl;
	z->vdev.device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING | V4L2_CAP_READWRITE;
	video_set_drvdata(&z->vdev, z);
	ret = video_register_device(&z->vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		goto err_ctrl;
	dev_info(dev, "V4L2: /dev/video%d — %s (%ux%u)\n", z->vdev.num, inputs[idx].name, inputs[idx].w, inputs[idx].h);
	return 0;
err_ctrl:
	v4l2_ctrl_handler_free(&z->hdl);
	v4l2_device_unregister(&z->v4l2_dev);
	return ret;
}

static int zcam_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *bus;
	struct zdrv *d;
	struct zcam *z;
	int ret;

	d = devm_kzalloc(dev, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;
	mutex_init(&d->busy);
	z = &d->z[0];
	z->dev = dev;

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
	z->ana = devm_ioremap(dev, MIPIRX_ANA_BASE, 0x2000);
	z->mcfg = devm_ioremap(dev, MIPIRX_CFG_BASE, 0x1000);
	z->isp = devm_ioremap(dev, ISP_BASE, 0x1000);
	if (!z->spm || !z->img || !z->top || !z->seninf || !z->pin || !z->ana || !z->mcfg || !z->isp) {
		ret = -ENOMEM;
		goto err_i2c;
	}

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		goto err_i2c;

	d->z[1] = d->z[0];			/* общие ресурсы; состояние узлов — своё */
	ret = zcam_node_init(&d->z[0], 0, &d->busy);
	if (ret)
		goto err_i2c;
	ret = zcam_node_init(&d->z[1], 1, &d->busy);
	if (ret) {
		zcam_node_free(&d->z[0]);
		goto err_i2c;
	}
	platform_set_drvdata(pdev, d);
	return 0;
err_i2c:
	i2c_put_adapter(z->adap);
	return ret;
}

static void zcam_remove(struct platform_device *pdev)
{
	struct zdrv *d = platform_get_drvdata(pdev);

	zcam_node_free(&d->z[1]);
	zcam_node_free(&d->z[0]);
	if (d->z[0].pwr_on || d->z[0].rails_on)
		zcam_off(&d->z[0]);
	if (d->z[1].pwr_on || d->z[1].rails_on)
		zcam_off(&d->z[1]);
	i2c_put_adapter(d->z[0].adap);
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
		.name = "zh960-camera",
		.of_match_table = zcam_of,
	},
};
module_platform_driver(zcam_drv);

MODULE_DESCRIPTION("ZH960 camera (MT6582 ISP/SENINF, GC2355/GC030A) V4L2 capture driver");
MODULE_LICENSE("GPL");
