// SPDX-License-Identifier: GPL-2.0
/*
 * ALSA-драйвер звука MT6582 (AFE) + аналоговая часть PMIC MT6323 для планшета ZH960.
 *
 * Не ASoC и не порт AudDrv MediaTek. Воспроизведение повторяет последовательность регистров, снятую со стокового
 * Android (research/android-dump/audio/); частоты, запись и коды частот — по HAL MediaTek для MT6592/MT6582 + MT6323
 * (AudioPlatformDevice / AudioMachineDevice / AudioDigitalControl / AudioInterConnection; значения для 44,1 кГц
 * совпадают со снятыми со стока побитно).
 *
 *   воспроизведение: DRAM (DL1, S16_LE стерео, 8–48 кГц) -> ADDA DL SRC2 -> PMIC ABB -> ЦАП/усилитель наушников MT6323
 *                    -> внешний усилитель динамика (GPIO 119);
 *   запись:          микрофон -> PGA/АЦП MT6323 (MICBIAS) -> PMIC ABB UL -> ADDA UL SRC -> I03/I04 -> O09/O10 -> VUL
 *                    (S16_LE стерео, 8/16/32/48 кГц — других частот у АЦП нет).
 *
 * Регистры AFE: 0x11220000 (32 бита). Регистры PMIC — через pwrap (regmap родителя mt6397):
 *   0x700-0x712 AUDTOP_CON0..9, 0x102/0x108/0x10e TOP_CKPDN0/1/2, 0x4000-0x402e ABB_AFE.
 * Общие для двух направлений регистры (DAC_CON0, IRQ_MCU_CON, ADDA_UL_DL_CON0, ABB_AFE_CON0/1, AUDTOP_CON0) меняются
 * только своими битами.
 * ВНИМАНИЕ: чтение/запись AFE при выключенном клоке (INFRA audio) подвешивает шину — клок включается в open().
 */
#include <linux/clk.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/mfd/mt6397/core.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/seq_file.h>
#include <sound/jack.h>
#include <sound/control.h>
#include <sound/core.h>
#include <sound/initval.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/tlv.h>

/* AFE (смещения от 0x11220000) */
#define AUDIO_TOP_CON0		0x000
#define AFE_DAC_CON0		0x010
#define AFE_DAC_CON1		0x014
#define AFE_I2S_CON		0x018
#define AFE_CONN1		0x024
#define AFE_CONN2		0x028
#define AFE_CONN3		0x02c
#define AFE_CONN4		0x030
#define AFE_I2S_CON1		0x034
#define AFE_I2S_CON2		0x038
#define AFE_DL1_BASE		0x040
#define AFE_DL1_CUR		0x044
#define AFE_DL1_END		0x048
#define AFE_VUL_BASE		0x080
#define AFE_VUL_END		0x088	/* как в стоке AudDrv_Afe.h: END перед CUR */
#define AFE_VUL_CUR		0x08c
#define AFE_ADDA_DL_SRC2_CON0	0x108
#define AFE_ADDA_DL_SRC2_CON1	0x10c
#define AFE_ADDA_UL_SRC_CON0	0x114
#define AFE_ADDA_TOP_CON0	0x120
#define AFE_ADDA_UL_DL_CON0	0x124
#define AFE_ADDA_NEWIF_CFG0	0x138
#define AFE_ADDA_NEWIF_CFG1	0x13c
#define AFE_GAIN2_CON0		0x428
#define AFE_GAIN2_CON1		0x42c
#define AFE_GAIN2_CON2		0x430
#define AFE_GAIN2_CON3		0x434
#define AFE_GAIN2_CONN		0x438
#define AFE_GAIN2_CONN2		0x440
#define AFE_ASRC_BASE		0x500	/* CON0..CON11: 0x500+4n; CON13..CON21: 0x550+4(n-13) */
#define AFE_IRQ_MCU_CON		0x3a0
#define AFE_IRQ_STATUS		0x3a4
#define AFE_IRQ_CLR		0x3a8
#define AFE_IRQ_CNT1		0x3ac
#define AFE_IRQ_CNT2		0x3b0
#define AFE_MEMIF_MAXLEN	0x3d4

#define DAC_AFE_ON		BIT(0)
#define DAC_DL1_ON		BIT(1)
#define DAC_VUL_ON		BIT(3)
#define DAC_AFE_ON_RETM		BIT(12)
#define DAC_DL1_RETM		BIT(13)

#define IRQ1_ON			BIT(0)		/* DL1 */
#define IRQ2_ON			BIT(1)		/* VUL */

#define AUDIO_TOP_CON0_ON	0x60004000
#define AUDIO_TOP_CON0_OFF	0x00004044
#define CONN1_DL1_L		0x00200000	/* I05 -> O03 */
#define CONN2_DL1_R		0x00000040	/* I06 -> O04 */
#define CONN3_UL		(BIT(0) | BIT(3))	/* I03 -> O09, I04 -> O10 (ADC L/R -> VUL) */
#define MAXLEN_IDLE		0x11111111
#define MAXLEN_PLAY		0x11111110

/* PMIC MT6323 */
#define PMIC_TOP_CKPDN0		0x102
#define PMIC_TOP_CKPDN1_SET	0x10a
#define PMIC_TOP_CKPDN1_CLR	0x10c
#define PMIC_TOP_CKPDN2_CLR	0x112
#define AUDTOP_CON0		0x700
#define AUDTOP_CON1		0x702
#define AUDTOP_CON2		0x704
#define AUDTOP_CON3		0x706
#define AUDTOP_CON4		0x708
#define AUDTOP_CON5		0x70a
#define AUDTOP_CON6		0x70c
#define AUDTOP_CON8		0x710
#define ABB_AFE_CON0		0x4000
#define ABB_AFE_CON1		0x4002
#define ABB_AFE_CON3		0x4006
#define ABB_AFE_CON4		0x4008
#define ABB_AFE_CON10		0x4014
#define ABB_AFE_CON11		0x4016
#define ABB_AFE_NEWIF_CFG0	0x4024
#define ABB_AFE_NEWIF_CFG2	0x4028

#define GPIO_SPK_AMP		119	/* внешний усилитель динамика */
#define GPIO_DOUT		0x400

/* Коды частот. AFE (DAC_CON1, I2S_CON1, IRQ_MCU_CON, ABB_AFE_CON1[3:0]): 8k 0, 11.025k 1, 12k 2, 16k 4, 22.05k 5,
 * 24k 6, 32k 8, 44.1k 9, 48k 10. DL SRC2 и PMIC NEWIF_CFG0: 0..8 по порядку. */
struct afe_rate { unsigned int hz; u8 afe; u8 newif; };
static const struct afe_rate afe_rates[] = {
	{ 8000, 0, 0 }, { 11025, 1, 1 }, { 12000, 2, 2 }, { 16000, 4, 3 }, { 22050, 5, 4 },
	{ 24000, 6, 5 }, { 32000, 8, 6 }, { 44100, 9, 7 }, { 48000, 10, 8 },
};
static const unsigned int ul_rates[] = { 8000, 16000, 32000, 48000 };
static const struct snd_pcm_hw_constraint_list ul_rate_list = { .count = ARRAY_SIZE(ul_rates), .list = ul_rates };

static const struct afe_rate *afe_rate_of(unsigned int hz)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(afe_rates); i++)
		if (afe_rates[i].hz == hz)
			return &afe_rates[i];
	return &afe_rates[7];
}

/* Цифровая громкость DL: поле усиления [31:16] AFE_ADDA_DL_SRC2_CON1 (линейный множитель, 0xf74f = 0 дБ, как в стоке).
 * Шаг 0,5 дБ, диапазон -50..0 дБ, позиция 0 = тишина. Таблица: 0xf74f * 10^(-(100-i)/40). */
#define VOL_STEPS		100
#define VOL_DEFAULT		VOL_STEPS
static const u16 dl_gain_tbl[VOL_STEPS + 1] = {
	0x0000, 0x00d4, 0x00e1, 0x00ee, 0x00fc, 0x010b, 0x011b, 0x012c, 0x013d, 0x0150,
	0x0164, 0x0179, 0x018f, 0x01a7, 0x01c0, 0x01db, 0x01f7, 0x0215, 0x0234, 0x0256,
	0x0279, 0x029f, 0x02c6, 0x02f0, 0x031d, 0x034c, 0x037e, 0x03b3, 0x03eb, 0x0427,
	0x0466, 0x04a9, 0x04ef, 0x053a, 0x0589, 0x05dd, 0x0636, 0x0695, 0x06f8, 0x0762,
	0x07d2, 0x0849, 0x08c6, 0x094b, 0x09d8, 0x0a6e, 0x0b0c, 0x0bb4, 0x0c65, 0x0d21,
	0x0de8, 0x0ebb, 0x0f9b, 0x1087, 0x1182, 0x128c, 0x13a5, 0x14cf, 0x160b, 0x1759,
	0x18bb, 0x1a32, 0x1bc0, 0x1d65, 0x1f22, 0x20fb, 0x22ef, 0x2501, 0x2732, 0x2985,
	0x2bfa, 0x2e96, 0x3158, 0x3445, 0x375e, 0x3aa5, 0x3e1f, 0x41cd, 0x45b3, 0x49d5,
	0x4e35, 0x52d7, 0x57c0, 0x5cf3, 0x6275, 0x684a, 0x6e78, 0x7504, 0x7bf3, 0x834b,
	0x8b12, 0x9350, 0x9c0b, 0xa54a, 0xaf15, 0xb975, 0xc472, 0xd016, 0xdc6a, 0xe979,
	0xf74f,
};
static const DECLARE_TLV_DB_SCALE(vol_tlv, -5000, 50, 1);

#define GAIN_DEFAULT		3
#define GAIN_MAX		5	/* аналоговое усиление выше 5 не используем: код 3 = уровень стока при обычной громкости */
#define MIC_GAIN_DEFAULT	5	/* PGA: код 2 = +6 дБ (HAL), шаг 6 дБ (замер 2026-12-09); 5 = +24 дБ — встроенный микрофон тихий */
#define MIC_GAIN_MAX		5

/* вход PGA (HAL AnalogSetMux): 0 = MIC1, 1 = MIC2, 2 = MIC3 */
static const char * const mic_src_txt[] = { "MIC1", "MIC2", "MIC3" };

struct mt6582_afe {
	struct device *dev;
	struct snd_card *card;
	void __iomem *base;
	void __iomem *gpio;
	struct regmap *pmic;
	struct clk *clk;
	int irq;
	struct mutex lock;
	struct snd_pcm_substream *play, *cap;
	int users;		/* открытых потоков (клок и питание AFE) */
	bool analog_on;		/* DL-аналог */
	bool ul_on;		/* UL-аналог */
	bool spk_on;		/* ручка «Speaker Amp» */
	bool fm_on;		/* маршрут FM: I2S из CONSYS -> ASRC -> GAIN2 -> DL SRC2 -> ЦАП */
	u32 fm_vol;		/* GAIN2_CON1: 0x80000 = 0 дБ */
	bool amp_on;
	bool hp;		/* наушники вставлены (ACCDET) — усилитель динамика выключен */
	int hp_raw;		/* STATE_RG ACCDET: биты 7:6 (3 = нет джека) */
	struct snd_jack *jack;
	struct delayed_work jack_work;
	int gain;
	int vol;		/* 0..VOL_STEPS, «Master Playback Volume» */
	int mic_gain;
	int mic_src;
	unsigned int spurious;	/* подряд «пустых» прерываний */
	unsigned int n_irq, n_none, n_play, n_cap, last_st;	/* отладка: счётчики прерываний */
	u32 last_ptr[2];
	bool hw_on;		/* клок и питание AFE включены: только тогда ISR трогает регистры (иначе шина виснет) */
	struct dentry *dbg;
};

static inline u32 afe_rd(struct mt6582_afe *a, u32 off) { return readl(a->base + off); }
static inline void afe_wr(struct mt6582_afe *a, u32 off, u32 v) { writel(v, a->base + off); }
static void afe_upd(struct mt6582_afe *a, u32 off, u32 mask, u32 v)
{
	afe_wr(a, off, (afe_rd(a, off) & ~mask) | (v & mask));
}

static void pm_wr(struct mt6582_afe *a, u32 reg, u32 v) { regmap_write(a->pmic, reg, v); }
static void pm_upd(struct mt6582_afe *a, u32 reg, u32 mask, u32 v) { regmap_update_bits(a->pmic, reg, mask, v); }

static void spk_amp(struct mt6582_afe *a, bool on)
{
	unsigned int pin = GPIO_SPK_AMP, reg = GPIO_DOUT + 0x10 * (pin / 16), bit = BIT(pin % 16);
	u32 v = readl(a->gpio + reg);

	on = on && !a->hp;		/* с наушниками динамик молчит */
	writel(on ? (v | bit) : (v & ~bit), a->gpio + reg);
	a->amp_on = on;
}

static void pmic_aud_clk_on(struct mt6582_afe *a)
{
	regmap_write(a->pmic, PMIC_TOP_CKPDN1_CLR, BIT(8));	/* RG_AUD_26M_PDN */
	regmap_write(a->pmic, PMIC_TOP_CKPDN2_CLR, BIT(7));	/* RG_AUD26M_DIV4_CK_PDN */
	regmap_update_bits(a->pmic, PMIC_TOP_CKPDN0, BIT(0), BIT(0));	/* RG_CLKSQ_EN_AUD */
}

/* смена режима верхнего уровня ABB (HAL TopCtlChangeTrigger): переключить бит 8 ABB_AFE_CON11 */
static void abb_top_trigger(struct mt6582_afe *a)
{
	unsigned int v = 0;

	regmap_read(a->pmic, ABB_AFE_CON11, &v);
	pm_upd(a, ABB_AFE_CON11, BIT(8), (v & BIT(0)) ? 0 : BIT(8));
}

/* аналоговый тракт DL: ЦАП + усилитель наушников MT6323; последовательность и значения — со стока */
static void analog_up(struct mt6582_afe *a, const struct afe_rate *r)
{
	if (a->analog_on)
		return;
	pmic_aud_clk_on(a);
	if (a->ul_on)				/* запись уже держит 1,4/2,4 В и свой вход — не трогаем [11:0] */
		pm_upd(a, AUDTOP_CON0, 0xf000, 0x7000);
	else
		pm_wr(a, AUDTOP_CON0, 0x7012);	/* UL L: VCM14_EN (как в стоке при воспроизведении) */
	if (!a->ul_on) {
		pm_wr(a, AUDTOP_CON1, 0x0120);
		pm_wr(a, AUDTOP_CON2, 0x00c0);
	}
	pm_wr(a, AUDTOP_CON6, 0x37e2);		/* исходное значение стока */
	pm_wr(a, AUDTOP_CON5, 0x0014 | (a->gain << 12) | (a->gain << 8));
	usleep_range(1000, 2000);
	pm_wr(a, AUDTOP_CON6, 0xf5ba);		/* AVCMGEN_EN, AUDDL_VREF24_EN, ADACCK_EN, DEPOP */
	msleep(20);
	pm_wr(a, AUDTOP_CON4, 0x007c);		/* ABIAS, ЦАП L/R, выходные буферы L/R включены, mute снят */
	msleep(10);

	/* цифровая часть PMIC (ABB): частота DL */
	pm_upd(a, ABB_AFE_CON1, 0x000f, r->afe);
	pm_wr(a, ABB_AFE_NEWIF_CFG0, (r->newif << 12) | 0x0330);
	a->analog_on = true;
}

static void analog_down(struct mt6582_afe *a)
{
	if (!a->analog_on)
		return;
	pm_wr(a, AUDTOP_CON4, 0x0000);
	msleep(5);
	pm_wr(a, AUDTOP_CON6, 0x37e2);
	pm_wr(a, AUDTOP_CON5, 0x0014);
	if (a->ul_on) {
		pm_upd(a, AUDTOP_CON0, 0xf000, 0x7000);
	} else {
		pm_wr(a, AUDTOP_CON0, 0x6012);
		regmap_write(a->pmic, PMIC_TOP_CKPDN1_SET, BIT(8));
	}
	a->analog_on = false;
}

/* аналоговый тракт UL по HAL (AudioMachineDevice::AnalogOpen DEVICE_IN_ADC1/2, AnalogSetMux) */
static void ul_mux(struct mt6582_afe *a)
{
	/* L: MIC1 0, MIC2 1, MIC3 4 (+ CON3 бит 8); R: MIC1 0x40 (+ CON3 бит 9), MIC2 0x10, MIC3 0x00 */
	static const u16 l_sel[] = { 0x0, 0x1, 0x4 }, r_sel[] = { 0x40, 0x10, 0x00 };
	int s = a->mic_src;

	pm_upd(a, AUDTOP_CON3, BIT(8) | BIT(9), (s == 2 ? BIT(8) : 0) | (s == 0 ? BIT(9) : 0));
	pm_upd(a, AUDTOP_CON0, 0x000f, l_sel[s]);
	pm_upd(a, AUDTOP_CON1, 0x00f0, r_sel[s]);
}

static void ul_gain(struct mt6582_afe *a)
{
	pm_upd(a, AUDTOP_CON1, 0x0700, a->mic_gain << 8);	/* R PGA */
	pm_upd(a, AUDTOP_CON0, 0x0070, a->mic_gain << 4);	/* L PGA */
}

static void ul_analog_up(struct mt6582_afe *a, unsigned int hz)
{
	unsigned int ul_newif = hz == 48000 ? 3 : 1, ul_freq = hz == 48000 ? 1 : 0;

	if (a->ul_on)
		return;
	pmic_aud_clk_on(a);
	/* цифровая часть PMIC (HAL AudioPlatformDevice::AnalogOpen DEVICE_IN_ADC) */
	pm_wr(a, ABB_AFE_NEWIF_CFG2, 0x302f | (ul_newif << 10));
	pm_upd(a, ABB_AFE_CON1, BIT(4), ul_freq << 4);
	abb_top_trigger(a);
	pm_upd(a, ABB_AFE_CON0, BIT(1), BIT(1));
	/* аналог */
	pm_upd(a, AUDTOP_CON0, 0x7f80, 0x7800);		/* L: 1,4 В и 2,4 В */
	pm_upd(a, AUDTOP_CON2, 0x00ff, 0x00f0);		/* R: 1,4 В и 2,4 В */
	ul_mux(a);
	ul_gain(a);
	pm_upd(a, AUDTOP_CON8, BIT(3), BIT(3));		/* MICBIAS */
	pm_upd(a, AUDTOP_CON0, 0x0180, 0x0180);		/* L: АЦП + PGA */
	pm_upd(a, AUDTOP_CON2, 0x0003, 0x0003);		/* R: АЦП + PGA */
	a->ul_on = true;
}

static void ul_analog_down(struct mt6582_afe *a)
{
	if (!a->ul_on)
		return;
	pm_upd(a, AUDTOP_CON0, 0x0180, 0);
	pm_upd(a, AUDTOP_CON2, 0x0003, 0);
	pm_upd(a, AUDTOP_CON0, 0x7f80, a->analog_on ? 0x7000 : 0x6000);
	pm_upd(a, AUDTOP_CON2, 0x00ff, 0x00c0);
	pm_upd(a, AUDTOP_CON3, BIT(8) | BIT(9), 0);		/* вход: «открыт» (без утечки MICBIAS) */
	pm_upd(a, AUDTOP_CON0, 0x000f, 0x3);
	pm_upd(a, AUDTOP_CON1, 0x00f0, 0x20);
	pm_upd(a, AUDTOP_CON8, BIT(3), 0);
	pm_upd(a, ABB_AFE_CON0, BIT(1), 0);
	if (!a->analog_on)
		regmap_write(a->pmic, PMIC_TOP_CKPDN1_SET, BIT(8));
	a->ul_on = false;
}

static irqreturn_t afe_irq(int irq, void *data)
{
	struct mt6582_afe *a = data;
	u32 st;

	a->n_irq++;
	if (!READ_ONCE(a->hw_on)) {
		a->n_none++;
		return IRQ_NONE;	/* без клока регистры читать нельзя; «nobody cared» ядра выключит линию при шторме */
	}
	st = afe_rd(a, AFE_IRQ_STATUS);
	a->last_st = st;
	st &= 0xf;
	if (!st) {		/* линия активна без статуса — гасим источники, иначе шторм */
		afe_upd(a, AFE_IRQ_MCU_CON, IRQ1_ON | IRQ2_ON, 0);
		afe_wr(a, AFE_IRQ_CLR, 0xff);
		if (++a->spurious == 10000) {	/* не помогло: линию выключаем, иначе CPU занят навсегда */
			disable_irq_nosync(irq);
			dev_err(a->dev, "шторм прерываний AFE (MCU_CON=%08x STATUS=%08x) — IRQ выключено\n",
				afe_rd(a, AFE_IRQ_MCU_CON), afe_rd(a, AFE_IRQ_STATUS));
		}
		return IRQ_NONE;
	}
	a->spurious = 0;
	afe_wr(a, AFE_IRQ_CLR, st);
	if ((st & 1) && a->play) {
		a->n_play++;
		snd_pcm_period_elapsed(a->play);
	}
	if ((st & 2) && a->cap) {
		a->n_cap++;
		snd_pcm_period_elapsed(a->cap);
	}
	return IRQ_HANDLED;
}

static const struct snd_pcm_hardware afe_hw_play = {
	.info = SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID | SNDRV_PCM_INFO_INTERLEAVED |
		SNDRV_PCM_INFO_BLOCK_TRANSFER,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_8000_48000,
	.rate_min = 8000, .rate_max = 48000,
	.channels_min = 2, .channels_max = 2,
	.buffer_bytes_max = 128 * 1024,
	.period_bytes_min = 2048, .period_bytes_max = 32 * 1024,
	.periods_min = 2, .periods_max = 32,
};

static const struct snd_pcm_hardware afe_hw_cap = {
	.info = SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID | SNDRV_PCM_INFO_INTERLEAVED |
		SNDRV_PCM_INFO_BLOCK_TRANSFER,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_8000 | SNDRV_PCM_RATE_16000 | SNDRV_PCM_RATE_32000 | SNDRV_PCM_RATE_48000,
	.rate_min = 8000, .rate_max = 48000,
	.channels_min = 2, .channels_max = 2,
	.buffer_bytes_max = 64 * 1024,
	.period_bytes_min = 256, .period_bytes_max = 16 * 1024,
	.periods_min = 2, .periods_max = 32,
};

static int afe_open(struct snd_pcm_substream *ss)
{
	struct mt6582_afe *a = snd_pcm_substream_chip(ss);
	bool cap = ss->stream == SNDRV_PCM_STREAM_CAPTURE;
	int ret;

	ret = clk_prepare_enable(a->clk);
	if (ret)
		return ret;
	mutex_lock(&a->lock);
	if (a->users++ == 0) {
		afe_wr(a, AUDIO_TOP_CON0, AUDIO_TOP_CON0_ON);
		WRITE_ONCE(a->hw_on, true);
	}
	if (cap)
		a->cap = ss;
	else
		a->play = ss;
	mutex_unlock(&a->lock);
	ss->runtime->hw = cap ? afe_hw_cap : afe_hw_play;
	snd_pcm_hw_constraint_integer(ss->runtime, SNDRV_PCM_HW_PARAM_PERIODS);
	if (cap)
		snd_pcm_hw_constraint_list(ss->runtime, 0, SNDRV_PCM_HW_PARAM_RATE, &ul_rate_list);
	return 0;
}

static void afe_common_off(struct mt6582_afe *a)
{
	/* ADDA и ABB выключаются, только когда оба направления остановлены */
	if (!a->fm_on && !(afe_rd(a, AFE_DAC_CON0) & (DAC_DL1_ON | DAC_VUL_ON))) {
		afe_wr(a, AFE_DAC_CON0, 0);
		afe_upd(a, AFE_ADDA_UL_DL_CON0, BIT(0), 0);
	}
}

static int afe_close(struct snd_pcm_substream *ss)
{
	struct mt6582_afe *a = snd_pcm_substream_chip(ss);

	mutex_lock(&a->lock);
	if (ss->stream == SNDRV_PCM_STREAM_CAPTURE) {
		a->cap = NULL;
		afe_upd(a, AFE_DAC_CON0, DAC_VUL_ON, 0);
		afe_upd(a, AFE_IRQ_MCU_CON, IRQ2_ON, 0);
		afe_upd(a, AFE_ADDA_UL_SRC_CON0, BIT(0), 0);
		afe_upd(a, AFE_CONN3, CONN3_UL, 0);
		ul_analog_down(a);
	} else {
		a->play = NULL;
		afe_upd(a, AFE_DAC_CON0, DAC_DL1_ON | DAC_DL1_RETM, 0);
		afe_upd(a, AFE_IRQ_MCU_CON, IRQ1_ON, 0);
		if (a->amp_on && !a->fm_on)
			spk_amp(a, false);
		if (!a->fm_on)
			analog_down(a);
	}
	afe_common_off(a);
	if (--a->users == 0) {
		afe_upd(a, AFE_IRQ_MCU_CON, IRQ1_ON | IRQ2_ON, 0);
		afe_wr(a, AFE_IRQ_CLR, 0xff);
		WRITE_ONCE(a->hw_on, false);
		synchronize_irq(a->irq);	/* дождаться ISR на другом CPU, прежде чем снять клок */
		afe_wr(a, AUDIO_TOP_CON0, AUDIO_TOP_CON0_OFF);	/* AFE и I2S — power down */
	}
	mutex_unlock(&a->lock);
	clk_disable_unprepare(a->clk);
	return 0;
}

static int afe_prepare_play(struct mt6582_afe *a, struct snd_pcm_substream *ss)
{
	struct snd_pcm_runtime *rt = ss->runtime;
	const struct afe_rate *r = afe_rate_of(rt->rate);
	u32 base = lower_32_bits(rt->dma_addr), bytes = snd_pcm_lib_buffer_bytes(ss);
	u32 src2 = (r->newif << 28) | (0x03 << 24) | (0x03 << 11) | BIT(1);

	if (r->hz == 8000 || r->hz == 16000)
		src2 |= BIT(5);			/* «голосовой» режим SRC2 (HAL) */
	if (a->analog_on && (afe_rd(a, AFE_DAC_CON1) & 0xf) != r->afe)
		analog_down(a);			/* смена частоты: перенастроить PMIC */
	analog_up(a, r);

	afe_upd(a, AFE_DAC_CON0, DAC_DL1_ON | DAC_DL1_RETM, 0);
	afe_upd(a, AFE_DAC_CON1, 0xf, r->afe);		/* DL1: стерео 16 бит */
	afe_wr(a, AFE_I2S_CON2, 0x08000000);
	afe_wr(a, AFE_I2S_CON1, (r->afe << 8) | BIT(3));	/* I2S DAC: частота, формат I2S, выключен */
	afe_upd(a, AFE_ADDA_NEWIF_CFG0, 0xffffffff, 0x03f87200 | (afe_rd(a, AFE_ADDA_NEWIF_CFG0) & 1));
	if (!a->cap)
		afe_wr(a, AFE_ADDA_NEWIF_CFG1, 0x03117180);
	afe_wr(a, AFE_ADDA_DL_SRC2_CON1, (u32)dl_gain_tbl[a->vol] << 16);
	afe_wr(a, AFE_ADDA_DL_SRC2_CON0, src2);
	afe_wr(a, AFE_CONN1, CONN1_DL1_L);
	afe_wr(a, AFE_CONN2, CONN2_DL1_R);

	afe_wr(a, AFE_DL1_BASE, base);
	afe_wr(a, AFE_DL1_END, base + bytes - 1);
	afe_wr(a, AFE_IRQ_CNT1, rt->period_size);
	afe_upd(a, AFE_IRQ_MCU_CON, 0xf0, r->afe << 4);
	afe_wr(a, AFE_IRQ_CLR, BIT(0));
	return 0;
}

static int afe_prepare_cap(struct mt6582_afe *a, struct snd_pcm_substream *ss)
{
	struct snd_pcm_runtime *rt = ss->runtime;
	const struct afe_rate *r = afe_rate_of(rt->rate);
	u32 base = lower_32_bits(rt->dma_addr), bytes = snd_pcm_lib_buffer_bytes(ss);
	unsigned int mode = r->hz == 8000 ? 0 : r->hz == 16000 ? 1 : r->hz == 32000 ? 2 : 3;

	if (a->ul_on)
		ul_analog_down(a);		/* частота АЦП задаётся при включении */
	ul_analog_up(a, r->hz);

	afe_upd(a, AFE_DAC_CON0, DAC_VUL_ON, 0);
	afe_upd(a, AFE_ADDA_TOP_CON0, BIT(0), 0);			/* внутренний АЦП (PMIC) */
	afe_upd(a, AFE_ADDA_UL_SRC_CON0, 0x001e0000, ((mode << 2) | mode) << 17);
	afe_upd(a, AFE_ADDA_NEWIF_CFG0, BIT(0), BIT(0));		/* up8x txif sat on */
	afe_upd(a, AFE_ADDA_NEWIF_CFG1, 0x00000c00, (mode < 3 ? 1 : 3) << 10);
	afe_upd(a, AFE_DAC_CON1, 0x000f0000, r->afe << 16);		/* VUL: частота, стерео */
	afe_upd(a, AFE_CONN3, CONN3_UL, CONN3_UL);

	afe_wr(a, AFE_VUL_BASE, base);
	afe_wr(a, AFE_VUL_END, base + bytes - 1);
	afe_wr(a, AFE_IRQ_CNT2, rt->period_size);
	afe_upd(a, AFE_IRQ_MCU_CON, 0xf00, r->afe << 8);
	afe_wr(a, AFE_IRQ_CLR, BIT(1));
	return 0;
}

static int afe_prepare(struct snd_pcm_substream *ss)
{
	struct mt6582_afe *a = snd_pcm_substream_chip(ss);
	int ret;

	mutex_lock(&a->lock);
	if (ss->stream == SNDRV_PCM_STREAM_CAPTURE)
		ret = afe_prepare_cap(a, ss);
	else
		ret = afe_prepare_play(a, ss);
	mutex_unlock(&a->lock);
	return ret;
}

static int afe_trigger_play(struct mt6582_afe *a, bool on)
{
	if (on) {
		afe_wr(a, AFE_MEMIF_MAXLEN, MAXLEN_PLAY);
		afe_upd(a, AFE_I2S_CON1, BIT(0), BIT(0));
		afe_upd(a, AFE_ADDA_UL_DL_CON0, BIT(0), BIT(0));
		afe_upd(a, AFE_ADDA_DL_SRC2_CON0, BIT(0), BIT(0));
		pm_wr(a, ABB_AFE_CON3, 0x02bf);
		pm_wr(a, ABB_AFE_CON4, 0x0298);
		pm_upd(a, ABB_AFE_CON11, 0x0303, 0x0303);
		pm_wr(a, ABB_AFE_CON10, 0x0001);
		pm_upd(a, ABB_AFE_CON0, BIT(0), BIT(0));
		afe_wr(a, AFE_IRQ_CLR, BIT(0));
		afe_upd(a, AFE_IRQ_MCU_CON, IRQ1_ON, IRQ1_ON);
		afe_upd(a, AFE_DAC_CON0, DAC_AFE_ON | DAC_DL1_ON | DAC_AFE_ON_RETM | DAC_DL1_RETM,
			DAC_AFE_ON | DAC_DL1_ON | DAC_AFE_ON_RETM | DAC_DL1_RETM);
		if (a->spk_on)
			spk_amp(a, true);
	} else {
		if (!a->fm_on)
			spk_amp(a, false);
		afe_upd(a, AFE_DAC_CON0, DAC_DL1_ON | DAC_DL1_RETM, 0);
		afe_upd(a, AFE_IRQ_MCU_CON, IRQ1_ON, 0);
		afe_wr(a, AFE_IRQ_CLR, BIT(0));
		afe_wr(a, AFE_MEMIF_MAXLEN, MAXLEN_IDLE);
		if (!a->fm_on) {	/* FM держит DL SRC2/ЦАП сам */
			afe_upd(a, AFE_ADDA_DL_SRC2_CON0, BIT(0), 0);
			afe_upd(a, AFE_I2S_CON1, BIT(0), 0);
			pm_upd(a, ABB_AFE_CON0, BIT(0), 0);
			pm_wr(a, ABB_AFE_CON10, 0x0000);
			if (!a->ul_on)
				pm_upd(a, ABB_AFE_CON11, 0x0303, 0);
			pm_wr(a, ABB_AFE_CON3, 0x0000);
			pm_wr(a, ABB_AFE_CON4, 0x0000);
		}
		afe_common_off(a);
	}
	return 0;
}

static int afe_trigger_cap(struct mt6582_afe *a, bool on)
{
	if (on) {
		afe_upd(a, AFE_ADDA_UL_SRC_CON0, BIT(0), BIT(0));
		afe_upd(a, AFE_ADDA_UL_DL_CON0, BIT(0), BIT(0));
		afe_wr(a, AFE_IRQ_CLR, BIT(1));
		afe_upd(a, AFE_IRQ_MCU_CON, IRQ2_ON, IRQ2_ON);
		afe_upd(a, AFE_DAC_CON0, DAC_AFE_ON | DAC_VUL_ON | DAC_AFE_ON_RETM,
			DAC_AFE_ON | DAC_VUL_ON | DAC_AFE_ON_RETM);
	} else {
		afe_upd(a, AFE_DAC_CON0, DAC_VUL_ON, 0);
		afe_upd(a, AFE_IRQ_MCU_CON, IRQ2_ON, 0);
		afe_wr(a, AFE_IRQ_CLR, BIT(1));
		afe_upd(a, AFE_ADDA_UL_SRC_CON0, BIT(0), 0);
		afe_common_off(a);
	}
	return 0;
}

static int afe_trigger(struct snd_pcm_substream *ss, int cmd)
{
	struct mt6582_afe *a = snd_pcm_substream_chip(ss);
	bool on;

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
	case SNDRV_PCM_TRIGGER_RESUME:
	case SNDRV_PCM_TRIGGER_PAUSE_RELEASE:
		on = true;
		break;
	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_SUSPEND:
	case SNDRV_PCM_TRIGGER_PAUSE_PUSH:
		on = false;
		break;
	default:
		return -EINVAL;
	}
	/* trigger в nonatomic-PCM вызывается в контексте процесса — мьютекс допустим */
	mutex_lock(&a->lock);
	if (ss->stream == SNDRV_PCM_STREAM_CAPTURE)
		afe_trigger_cap(a, on);
	else
		afe_trigger_play(a, on);
	mutex_unlock(&a->lock);
	return 0;
}

static snd_pcm_uframes_t afe_pointer(struct snd_pcm_substream *ss)
{
	struct mt6582_afe *a = snd_pcm_substream_chip(ss);
	struct snd_pcm_runtime *rt = ss->runtime;
	u32 cur = afe_rd(a, ss->stream == SNDRV_PCM_STREAM_CAPTURE ? AFE_VUL_CUR : AFE_DL1_CUR);
	u32 off = cur - lower_32_bits(rt->dma_addr);

	a->last_ptr[ss->stream] = cur;

	if (off >= snd_pcm_lib_buffer_bytes(ss))
		off = 0;
	return bytes_to_frames(rt, off);
}

static const struct snd_pcm_ops afe_ops = {
	.open = afe_open,
	.close = afe_close,
	.prepare = afe_prepare,
	.trigger = afe_trigger,
	.pointer = afe_pointer,
};

/* --- органы управления --- */
static int int_info(struct snd_ctl_elem_info *i, int max)
{
	i->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	i->count = 1;
	i->value.integer.min = 0;
	i->value.integer.max = max;
	return 0;
}

static int gain_info(struct snd_kcontrol *k, struct snd_ctl_elem_info *i) { return int_info(i, GAIN_MAX); }
static int vol_info(struct snd_kcontrol *k, struct snd_ctl_elem_info *i) { return int_info(i, VOL_STEPS); }
static int mic_gain_info(struct snd_kcontrol *k, struct snd_ctl_elem_info *i) { return int_info(i, MIC_GAIN_MAX); }

static int mic_src_info(struct snd_kcontrol *k, struct snd_ctl_elem_info *i)
{
	return snd_ctl_enum_info(i, 1, ARRAY_SIZE(mic_src_txt), mic_src_txt);
}

/* поле состояния, которое меняет ручка (private_value = смещение в struct mt6582_afe) */
#define AFE_FIELD(a, k)		((int *)((char *)(a) + (k)->private_value))

static int ctl_get(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);

	v->value.integer.value[0] = *AFE_FIELD(a, k);
	return 0;
}

static int ctl_get_enum(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);

	v->value.enumerated.item[0] = *AFE_FIELD(a, k);
	return 0;
}

static int gain_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);
	int g = clamp_val(v->value.integer.value[0], 0, GAIN_MAX), changed;

	mutex_lock(&a->lock);
	changed = g != a->gain;
	a->gain = g;
	if (a->analog_on)
		pm_wr(a, AUDTOP_CON5, 0x0014 | (g << 12) | (g << 8));
	mutex_unlock(&a->lock);
	return changed;
}

static int vol_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);
	int g = clamp_val(v->value.integer.value[0], 0, VOL_STEPS), changed;

	mutex_lock(&a->lock);
	changed = g != a->vol;
	a->vol = g;
	if (a->play)			/* применяется сразу, на лету */
		afe_upd(a, AFE_ADDA_DL_SRC2_CON1, 0xffff0000, (u32)dl_gain_tbl[g] << 16);
	mutex_unlock(&a->lock);
	return changed;
}

static int spk_get(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);

	v->value.integer.value[0] = a->spk_on;
	return 0;
}

static int spk_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);
	bool on = !!v->value.integer.value[0];
	int changed;

	mutex_lock(&a->lock);
	changed = on != a->spk_on;
	a->spk_on = on;
	if (a->play)			/* поток идёт — применить сразу */
		spk_amp(a, on);
	mutex_unlock(&a->lock);
	return changed;
}

static int mic_gain_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);
	int g = clamp_val(v->value.integer.value[0], 0, MIC_GAIN_MAX), changed;

	mutex_lock(&a->lock);
	changed = g != a->mic_gain;
	a->mic_gain = g;
	if (a->ul_on)
		ul_gain(a);
	mutex_unlock(&a->lock);
	return changed;
}

static int mic_src_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);
	int s = v->value.enumerated.item[0], changed;

	if (s >= ARRAY_SIZE(mic_src_txt))
		return -EINVAL;
	mutex_lock(&a->lock);
	changed = s != a->mic_src;
	a->mic_src = s;
	if (a->ul_on)
		ul_mux(a);
	mutex_unlock(&a->lock);
	return changed;
}


/*
 * FM: цифровой звук приёмника (CONSYS) приходит в AFE по I2S, ASRC приводит его к 44,1 кГц, GAIN2 и тот же DL SRC2/ЦАП, что у воспроизведения,
 * без памяти DL1. Значения регистров сняты со стокового Android (research/android-live/audio_fm_on.txt, FM включён).
 */
static const struct { u16 off; u32 val; } fm_asrc[] = {
	{ 0x504, 0xcb2 }, { 0x508, 0x400000 }, { 0x50c, 0x400000 }, { 0x510, 0xcb2 }, { 0x518, 0x10800 }, { 0x51c, 0x659 },
	{ 0x528, 0xc88316 }, { 0x52c, 0x6 }, { 0x550, 0x11 }, { 0x554, 0xdc8000 }, { 0x558, 0xa00000 }, { 0x55c, 0x75987 },
	{ 0x560, 0x1fbd }, { 0x564, 0x1964 }, { 0x568, 0xa00000 }, { 0x56c, 0x1b00 }, { 0x570, 0x1800 },
};

static void fm_route(struct mt6582_afe *a, bool on)
{
	const struct afe_rate *r = afe_rate_of(44100);
	u32 src2 = (r->newif << 28) | (0x03 << 24) | (0x03 << 11) | BIT(1);
	int i;

	if (on) {
		analog_up(a, r);
		afe_upd(a, AFE_DAC_CON1, 0xf0f, r->afe | (r->afe << 8));	/* как в стоке: 0x909 (DL1 + режим I2S) */
		afe_wr(a, AFE_I2S_CON2, 0x08000000);
		afe_wr(a, AFE_I2S_CON1, (r->afe << 8) | BIT(3));
		afe_upd(a, AFE_ADDA_NEWIF_CFG0, 0xffffffff, 0x03f87200 | (afe_rd(a, AFE_ADDA_NEWIF_CFG0) & 1));
		if (!a->cap)
			afe_wr(a, AFE_ADDA_NEWIF_CFG1, 0x03117180);
		afe_wr(a, AFE_ADDA_DL_SRC2_CON1, (u32)dl_gain_tbl[a->vol] << 16);
		afe_wr(a, AFE_ADDA_DL_SRC2_CON0, src2);
		if (!a->play) {
			afe_wr(a, AFE_CONN1, 0);
			afe_wr(a, AFE_CONN2, 0);
		}
		afe_upd(a, AFE_CONN4, 0x40000000, 0);
		afe_wr(a, AFE_ASRC_BASE, 1);
		for (i = 0; i < ARRAY_SIZE(fm_asrc); i++)
			afe_wr(a, fm_asrc[i].off, fm_asrc[i].val);
		afe_wr(a, AFE_GAIN2_CON1, a->fm_vol);
		afe_wr(a, AFE_GAIN2_CON2, 0x7c5e5);
		afe_wr(a, AFE_GAIN2_CON3, 0x83bcd);
		afe_wr(a, AFE_GAIN2_CONN, 0x810500);
		afe_wr(a, AFE_GAIN2_CONN2, 0);
		afe_wr(a, AFE_GAIN2_CON0, 0x4091);
		afe_wr(a, AFE_I2S_CON, 0x8000000d);
		afe_upd(a, AFE_I2S_CON1, BIT(0), BIT(0));
		afe_upd(a, AFE_ADDA_UL_DL_CON0, BIT(0), BIT(0));
		afe_upd(a, AFE_ADDA_DL_SRC2_CON0, BIT(0), BIT(0));
		pm_wr(a, ABB_AFE_CON3, 0x02ba);
		pm_wr(a, ABB_AFE_CON4, 0x0294);
		pm_upd(a, ABB_AFE_CON11, 0x0303, 0x0303);
		pm_wr(a, ABB_AFE_CON10, 0x0001);
		pm_upd(a, ABB_AFE_CON0, BIT(0), BIT(0));
		afe_upd(a, AFE_DAC_CON0, DAC_AFE_ON | DAC_AFE_ON_RETM, DAC_AFE_ON | DAC_AFE_ON_RETM);
		if (a->spk_on)
			spk_amp(a, true);
	} else {
		spk_amp(a, false);
		afe_upd(a, AFE_GAIN2_CON0, BIT(0), 0);
		afe_wr(a, AFE_GAIN2_CONN, 0);
		afe_wr(a, AFE_I2S_CON, 0x8000000c);
		if (!a->play) {
			afe_upd(a, AFE_ADDA_DL_SRC2_CON0, BIT(0), 0);
			afe_upd(a, AFE_I2S_CON1, BIT(0), 0);
			pm_upd(a, ABB_AFE_CON0, BIT(0), 0);
			pm_wr(a, ABB_AFE_CON10, 0x0000);
			if (!a->ul_on)
				pm_upd(a, ABB_AFE_CON11, 0x0303, 0);
			pm_wr(a, ABB_AFE_CON3, 0x0000);
			pm_wr(a, ABB_AFE_CON4, 0x0000);
			analog_down(a);
		}
	}
}

static int fm_sw_get(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);

	v->value.integer.value[0] = a->fm_on;
	return 0;
}

static int fm_sw_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);
	bool on = !!v->value.integer.value[0];
	int ret = 0;

	mutex_lock(&a->lock);
	if (on == a->fm_on)
		goto out;
	if (on) {
		ret = clk_prepare_enable(a->clk);
		if (ret)
			goto out;
		if (a->users++ == 0) {
			afe_wr(a, AUDIO_TOP_CON0, AUDIO_TOP_CON0_ON);
			WRITE_ONCE(a->hw_on, true);
		}
		a->fm_on = true;
		fm_route(a, true);
	} else {
		fm_route(a, false);
		a->fm_on = false;
		afe_common_off(a);
		if (--a->users == 0) {
			WRITE_ONCE(a->hw_on, false);
			synchronize_irq(a->irq);
			afe_wr(a, AUDIO_TOP_CON0, AUDIO_TOP_CON0_OFF);
		}
		clk_disable_unprepare(a->clk);
	}
	ret = 1;
out:
	mutex_unlock(&a->lock);
	return ret;
}

static int fm_vol_info(struct snd_kcontrol *k, struct snd_ctl_elem_info *i)
{
	i->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	i->count = 1;
	i->value.integer.min = 0;
	i->value.integer.max = 0x800000;
	return 0;
}

static int fm_vol_get(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);

	v->value.integer.value[0] = a->fm_vol;
	return 0;
}

static int fm_vol_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *v)
{
	struct mt6582_afe *a = snd_kcontrol_chip(k);
	u32 g = clamp_val(v->value.integer.value[0], 0, 0x800000);
	int changed;

	mutex_lock(&a->lock);
	changed = g != a->fm_vol;
	a->fm_vol = g;
	if (a->fm_on)
		afe_wr(a, AFE_GAIN2_CON1, g);
	mutex_unlock(&a->lock);
	return changed;
}

static const struct snd_kcontrol_new afe_ctls[] = {
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "Master Playback Volume",
	  .access = SNDRV_CTL_ELEM_ACCESS_READWRITE | SNDRV_CTL_ELEM_ACCESS_TLV_READ,
	  .info = vol_info, .get = ctl_get, .put = vol_put, .tlv.p = vol_tlv,
	  .private_value = offsetof(struct mt6582_afe, vol) },
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "Analog Output Gain",
	  .info = gain_info, .get = ctl_get, .put = gain_put,
	  .private_value = offsetof(struct mt6582_afe, gain) },
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "Speaker Amp",
	  .info = snd_ctl_boolean_mono_info, .get = spk_get, .put = spk_put },
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "Mic Capture Volume",
	  .info = mic_gain_info, .get = ctl_get, .put = mic_gain_put,
	  .private_value = offsetof(struct mt6582_afe, mic_gain) },
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "FM Playback Switch",
	  .info = snd_ctl_boolean_mono_info, .get = fm_sw_get, .put = fm_sw_put },
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "FM Playback Volume",
	  .info = fm_vol_info, .get = fm_vol_get, .put = fm_vol_put },
	{ .iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "Capture Source",
	  .info = mic_src_info, .get = ctl_get_enum, .put = mic_src_put,
	  .private_value = offsetof(struct mt6582_afe, mic_src) },
};

/* debugfs: /sys/kernel/debug/mt6582-afe/regs — регистры AFE (только при открытом потоке: без клока шина виснет) и PMIC */
static int regs_show(struct seq_file *m, void *unused)
{
	static const u16 afe_regs[] = { AUDIO_TOP_CON0, AFE_DAC_CON0, AFE_DAC_CON1, AFE_CONN1, AFE_CONN2, AFE_CONN3,
		AFE_I2S_CON1, AFE_I2S_CON2, AFE_DL1_BASE, AFE_DL1_CUR, AFE_DL1_END, AFE_VUL_BASE, AFE_VUL_CUR, AFE_VUL_END,
		AFE_ADDA_DL_SRC2_CON0, AFE_ADDA_DL_SRC2_CON1, AFE_ADDA_UL_SRC_CON0, 0x118, AFE_ADDA_TOP_CON0,
		AFE_ADDA_UL_DL_CON0, AFE_ADDA_NEWIF_CFG0, AFE_ADDA_NEWIF_CFG1, AFE_IRQ_MCU_CON, AFE_IRQ_STATUS,
		AFE_IRQ_CNT1, AFE_IRQ_CNT2, 0x3b8, 0x3c0, 0x3c4, AFE_MEMIF_MAXLEN,
		AFE_I2S_CON, AFE_CONN4, AFE_GAIN2_CON0, AFE_GAIN2_CON1, AFE_GAIN2_CON2, AFE_GAIN2_CON3, AFE_GAIN2_CONN,
		AFE_GAIN2_CONN2, 0x500, 0x504, 0x518, 0x528, 0x550, 0x554, 0x570 };
	static const u16 pm_regs[] = { PMIC_TOP_CKPDN0, 0x108, 0x10e, AUDTOP_CON0, AUDTOP_CON1, AUDTOP_CON2, AUDTOP_CON3,
		AUDTOP_CON4, AUDTOP_CON5, AUDTOP_CON6, 0x70e, AUDTOP_CON8, 0x712, ABB_AFE_CON0, ABB_AFE_CON1, 0x4004,
		ABB_AFE_CON3, ABB_AFE_CON4, 0x400a, 0x4012, ABB_AFE_CON10, ABB_AFE_CON11, 0x4018, 0x401a, 0x401c,
		ABB_AFE_NEWIF_CFG0, 0x4026, ABB_AFE_NEWIF_CFG2, 0x402a, 0x402c };
	struct mt6582_afe *a = m->private;
	unsigned int v;
	int i;

	mutex_lock(&a->lock);
	seq_printf(m, "users=%d play=%d cap=%d analog=%d ul=%d spurious=%u\n", a->users, !!a->play, !!a->cap,
		   a->analog_on, a->ul_on, a->spurious);
	seq_printf(m, "irq=%u none=%u play=%u cap=%u last_st=%08x ptr_play=%08x ptr_cap=%08x\n", a->n_irq, a->n_none,
		   a->n_play, a->n_cap, a->last_st, a->last_ptr[0], a->last_ptr[1]);
	if (a->users)
		for (i = 0; i < ARRAY_SIZE(afe_regs); i++)
			seq_printf(m, "AFE  %03x = %08x\n", afe_regs[i], afe_rd(a, afe_regs[i]));
	for (i = 0; i < ARRAY_SIZE(pm_regs); i++) {
		v = 0xdead;
		regmap_read(a->pmic, pm_regs[i], &v);
		seq_printf(m, "PMIC %04x = %04x\n", pm_regs[i], v);
	}
	mutex_unlock(&a->lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(regs);

/*
 * Детект джека наушников: блок ACCDET в MT6323 (регистры по reg_accdet.h стока). Прерывание PMIC не заведено — опрос 300 мс.
 * STATE_RG[7:6] (A,B компараторов): 3 = джек пуст, иначе вставлено (0 — наушники, 1 — гарнитура с микрофоном).
 * Выход на наушники — те же буферы L/R, что и на усилитель динамика (GPIO119), поэтому при вставке усилитель отключается.
 */
#define ACC_CKPDN_CLR		0x10c	/* TOP_CKPDN1_CLR: бит 9 = тактирование ACCDET */
#define ACC_RST_SET		0x116
#define ACC_RST_CLR		0x118
#define ACC_CTRL		0x77c
#define ACC_STATE_SWCTRL	0x77e
#define ACC_PWM_WIDTH		0x780
#define ACC_PWM_THRESH		0x782
#define ACC_EN_DELAY		0x784
#define ACC_DEB0		0x786
#define ACC_DEB1		0x788
#define ACC_DEB3		0x78c
#define ACC_STATE_RG		0x794

static void accdet_hw_init(struct mt6582_afe *a)
{
	regmap_write(a->pmic, ACC_CKPDN_CLR, BIT(9));
	regmap_write(a->pmic, ACC_RST_SET, BIT(4));
	usleep_range(100, 200);
	regmap_write(a->pmic, ACC_RST_CLR, BIT(4));
	pm_wr(a, ACC_PWM_WIDTH, 0x500);
	pm_wr(a, ACC_PWM_THRESH, 0x500);
	pm_wr(a, ACC_STATE_SWCTRL, 0x07);		/* CMP | VTH | MICBIAS */
	pm_wr(a, ACC_EN_DELAY, (1 << 15) | 0x1f);
	pm_wr(a, ACC_DEB0, 0x400);
	pm_wr(a, ACC_DEB1, 0x400);
	pm_wr(a, ACC_DEB3, 0x400);
	pm_wr(a, ACC_CTRL, 1);
}

static void jack_poll(struct work_struct *w)
{
	struct mt6582_afe *a = container_of(w, struct mt6582_afe, jack_work.work);
	unsigned int v = 0;
	bool hp;

	if (!regmap_read(a->pmic, ACC_STATE_RG, &v)) {
		a->hp_raw = (v >> 6) & 3;
		hp = a->hp_raw != 3;
		if (hp != a->hp) {
			mutex_lock(&a->lock);
			a->hp = hp;
			if (hp)
				spk_amp(a, false);
			else if (a->play && a->spk_on)
				spk_amp(a, true);
			mutex_unlock(&a->lock);
			snd_jack_report(a->jack, hp ? SND_JACK_HEADPHONE : 0);
			dev_info(a->dev, "джек: %s (ACCDET %#x)\n", hp ? "наушники вставлены" : "пусто", v);
		}
	}
	schedule_delayed_work(&a->jack_work, msecs_to_jiffies(300));
}

static void jack_stop(void *d) { cancel_delayed_work_sync(&((struct mt6582_afe *)d)->jack_work); }

static int accdet_dbg_show(struct seq_file *m, void *p)
{
	struct mt6582_afe *a = m->private;
	unsigned int v;

	regmap_read(a->pmic, ACC_STATE_RG, &v);
	seq_printf(m, "STATE_RG=%#06x (A,B=%u) jack=%d\n", v, (v >> 6) & 3, a->hp);
	regmap_read(a->pmic, ACC_CTRL, &v);
	seq_printf(m, "CTRL=%#06x\n", v);
	regmap_read(a->pmic, 0x790, &v);
	seq_printf(m, "IRQ_STS=%#06x\n", v);
	regmap_read(a->pmic, 0x792, &v);
	seq_printf(m, "CONTROL_RG=%#06x\n", v);
	regmap_read(a->pmic, 0x796, &v);
	seq_printf(m, "CUR_DEB=%#06x\n", v);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(accdet_dbg);

static void afe_dbg_remove(void *d) { debugfs_remove_recursive(d); }

static int afe_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np;
	struct platform_device *ppdev;
	struct mt6397_chip *chip;
	struct snd_card *card;
	struct mt6582_afe *a;
	struct snd_pcm *pcm;
	u32 gpio_phys;
	int ret, i;

	ret = snd_devm_card_new(dev, SNDRV_DEFAULT_IDX1, "MT6582", THIS_MODULE, sizeof(*a), &card);
	if (ret)
		return ret;
	a = card->private_data;
	a->dev = dev;
	a->card = card;
	a->gain = GAIN_DEFAULT;
	a->vol = VOL_DEFAULT;
	a->fm_vol = 0x80000;
	a->mic_gain = MIC_GAIN_DEFAULT;
	a->mic_src = 0;
	a->spk_on = true;
	mutex_init(&a->lock);

	np = of_parse_phandle(dev->of_node, "mediatek,pmic", 0);
	ppdev = np ? of_find_device_by_node(np) : NULL;
	of_node_put(np);
	if (!ppdev)
		return -EPROBE_DEFER;
	chip = dev_get_drvdata(&ppdev->dev);
	put_device(&ppdev->dev);
	if (!chip || !chip->regmap)
		return -EPROBE_DEFER;
	a->pmic = chip->regmap;

	a->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(a->base))
		return PTR_ERR(a->base);
	/* блок GPIO 0x10005000 принадлежит pinmux-узлу платы: свой resource не заводим, просто ioremap */
	ret = of_property_read_u32(dev->of_node, "jlinksz,gpio-phys", &gpio_phys);
	if (ret)
		return ret;
	a->gpio = devm_ioremap(dev, gpio_phys, 0x1000);
	if (!a->gpio)
		return -ENOMEM;
	a->clk = devm_clk_get(dev, "audio");
	if (IS_ERR(a->clk))
		return dev_err_probe(dev, PTR_ERR(a->clk), "clk audio\n");
	a->irq = platform_get_irq(pdev, 0);
	if (a->irq < 0)
		return a->irq;
	/*
	 * Прерывание — в потоке ядра, PCM — nonatomic: остановка потока (в т.ч. из snd_pcm_period_elapsed при drain)
	 * трогает PMIC через pwrap, а pwrap ждёт с usleep. Из жёсткого IRQ это «scheduling while atomic» и зависание CPU
	 * (случай 2026-12-09, журнал в /var/log/pstore/20261209-155730).
	 */
	ret = devm_request_threaded_irq(dev, a->irq, NULL, afe_irq, IRQF_ONESHOT, "mt6582-afe", a);
	if (ret)
		return ret;

	strscpy(card->driver, "mt6582-afe", sizeof(card->driver));
	strscpy(card->shortname, "ZH960", sizeof(card->shortname));
	strscpy(card->longname, "Jlinksz ZH960 (MT6582 AFE + MT6323)", sizeof(card->longname));

	ret = snd_pcm_new(card, "MT6582 AFE", 0, 1, 1, &pcm);
	if (ret)
		return ret;
	pcm->nonatomic = true;
	pcm->private_data = a;
	pcm->nonatomic = true;
	strscpy(pcm->name, "MT6582 DL1/VUL", sizeof(pcm->name));
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_PLAYBACK, &afe_ops);
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_CAPTURE, &afe_ops);
	snd_pcm_set_managed_buffer(pcm->streams[SNDRV_PCM_STREAM_PLAYBACK].substream, SNDRV_DMA_TYPE_DEV, dev,
				   64 * 1024, 128 * 1024);
	snd_pcm_set_managed_buffer(pcm->streams[SNDRV_PCM_STREAM_CAPTURE].substream, SNDRV_DMA_TYPE_DEV, dev,
				   32 * 1024, 64 * 1024);

	for (i = 0; i < ARRAY_SIZE(afe_ctls); i++) {
		ret = snd_ctl_add(card, snd_ctl_new1(&afe_ctls[i], a));
		if (ret)
			return ret;
	}
	ret = snd_jack_new(card, "Headphone Jack", SND_JACK_HEADPHONE, &a->jack, true, false);
	if (ret)
		return ret;
	a->hp_raw = 3;
	accdet_hw_init(a);
	INIT_DELAYED_WORK(&a->jack_work, jack_poll);
	devm_add_action_or_reset(dev, jack_stop, a);
	schedule_delayed_work(&a->jack_work, msecs_to_jiffies(500));
	ret = snd_card_register(card);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, card);
	a->dbg = debugfs_create_dir("mt6582-afe", NULL);
	debugfs_create_file("regs", 0400, a->dbg, a, &regs_fops);
	debugfs_create_file("accdet", 0400, a->dbg, a, &accdet_dbg_fops);
	devm_add_action_or_reset(dev, afe_dbg_remove, a->dbg);
	dev_info(dev, "звуковая карта зарегистрирована (динамик: GPIO %d, микрофон: АЦП MT6323)\n", GPIO_SPK_AMP);
	return 0;
}

static const struct of_device_id afe_of[] = { { .compatible = "jlinksz,mt6582-afe" }, { } };
MODULE_DEVICE_TABLE(of, afe_of);

static struct platform_driver afe_driver = {
	.probe = afe_probe,
	.driver = { .name = "mt6582-afe", .of_match_table = afe_of },
};
module_platform_driver(afe_driver);

MODULE_DESCRIPTION("MT6582 AFE + MT6323 audio (ZH960)");
MODULE_LICENSE("GPL");
