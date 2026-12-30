// SPDX-License-Identifier: GPL-2.0
/*
 * NEON-часть программного ISP камеры ZH960: две строки RAW10 (биты подряд) -> одна строка половинной ширины
 * (дебайер 2x2, баланс белого, гамма 2,0, YUYV или RGB24). Повторяет скалярный путь convert()/put_px().
 * Компилируется с NEON отдельно от остального модуля; вызывать только между kernel_neon_begin()/end().
 * Чтение заходит до 6 байт за конец строки — буфер scratch должен иметь запас.
 */
#include <linux/types.h>
#include <asm/neon-intrinsics.h>

#include "zh960-camera-neon.h"

/* 8 пикселей из 10 байт: пиксель i лежит в битах [10i, 10i+10) */
static inline uint16x8_t unpack8(const u8 *p)
{
	static const u8 idx_lo[8] = { 0, 1, 1, 2, 2, 3, 3, 4 };
	static const u8 idx_hi[8] = { 5, 6, 6, 7, 7, 8, 8, 9 };
	static const s16 shifts[8] = { 0, -2, -4, -6, 0, -2, -4, -6 };
	uint8x16_t q = vld1q_u8(p);
	uint8x8x2_t t = { { vget_low_u8(q), vget_high_u8(q) } };
	uint16x8_t v = vcombine_u16(vreinterpret_u16_u8(vtbl2_u8(t, vld1_u8(idx_lo))),
				    vreinterpret_u16_u8(vtbl2_u8(t, vld1_u8(idx_hi))));

	return vandq_u16(vshlq_u16(v, vld1q_s16(shifts)), vdupq_n_u16(0x3ff));
}

static inline uint16x8_t balance(uint16x8_t v, u16 gain)
{
	uint16x8_t r = vcombine_u16(vshrn_n_u32(vmull_n_u16(vget_low_u16(v), gain), 8),
				    vshrn_n_u32(vmull_n_u16(vget_high_u16(v), gain), 8));

	return vminq_u16(r, vdupq_n_u16(1023));
}

/* гамма 2,0: min из 6 отрезков (zh960_gamma_seg), вход 0..1023 -> выход 0..255; float-sqrt на A7 был втрое дороже всего остального */
static inline uint8x8_t gamma8(uint16x8_t v)
{
	int16x8_t x = vreinterpretq_s16_u16(vshlq_n_u16(v, 5)), y = vdupq_n_s16(255);
	int i;

	for (i = 0; i < ZH960_GAMMA_SEGS; i++)
		y = vminq_s16(y, vaddq_s16(vqrdmulhq_n_s16(x, zh960_gamma_seg[i][0]), vdupq_n_s16(zh960_gamma_seg[i][1])));
	return vqmovun_s16(y);
}

static inline uint8x8_t chroma(uint8x8_t pos, u8 kpos, uint8x8_t neg1, u8 kneg1, uint8x8_t neg2, u8 kneg2)
{
	uint16x8_t acc = vmull_u8(pos, vdup_n_u8(kpos));

	acc = vmlsl_u8(acc, neg1, vdup_n_u8(kneg1));
	acc = vmlsl_u8(acc, neg2, vdup_n_u8(kneg2));
	return vqmovun_s16(vaddq_s16(vrshrq_n_s16(vreinterpretq_s16_u16(acc), 8), vdupq_n_s16(128)));
}

/* среднее по парам соседних пикселей: 4 значения (повторены дважды) */
static inline uint8x8_t pairs(uint8x8_t v)
{
	uint16x4_t s = vpaddl_u8(v);

	return vshrn_n_u16(vcombine_u16(s, s), 1);
}

static inline uint16x8_t reverse8(uint16x8_t v)
{
	v = vrev64q_u16(v);
	return vcombine_u16(vget_high_u16(v), vget_low_u16(v));
}

void zh960_neon_half(const u8 *l0, const u8 *l1, u8 *out, const struct zh960_neon_cfg *c)
{
	unsigned int i, n = c->bw / 8;

	for (i = 0; i < n; i++) {
		/* без предвыборки строки читаются из DRAM с простоями (замер: 36 -> 30 мс на кадр) */
		unsigned int o = (c->hflip ? n - 1 - i : i) * 20;	/* 16 пикселей входа = 20 байт */
		uint16x8x2_t a = vuzpq_u16(unpack8(l0 + o), unpack8(l0 + o + 10));
		uint16x8x2_t b = vuzpq_u16(unpack8(l1 + o), unpack8(l1 + o + 10));
		uint16x8_t p[4] = { a.val[0], a.val[1], b.val[0], b.val[1] };
		uint16x8_t r16 = p[c->pr], g16 = vshrq_n_u16(vaddq_u16(p[c->pg1], p[c->pg2]), 1), b16 = p[c->pb];
		uint8x8_t r, g, bl;

		__builtin_prefetch(l0 + o + 192);
		__builtin_prefetch(l1 + o + 192);

		if (c->hflip) {
			r16 = reverse8(r16);
			g16 = reverse8(g16);
			b16 = reverse8(b16);
		}
		r = gamma8(balance(r16, c->wr));
		g = gamma8(g16);
		bl = gamma8(balance(b16, c->wb));
		if (c->rgb) {
			uint8x8x3_t px = { { r, g, bl } };

			vst3_u8(out, px);
			out += 24;
		} else {
			uint16x8_t y = vmull_u8(r, vdup_n_u8(66));
			uint8x8_t u, v;
			uint8x8x2_t px;

			y = vmlal_u8(y, g, vdup_n_u8(129));
			y = vmlal_u8(y, bl, vdup_n_u8(25));
			u = chroma(bl, 112, r, 38, g, 74);
			v = chroma(r, 112, g, 94, bl, 18);
			px.val[0] = vadd_u8(vrshrn_n_u16(y, 8), vdup_n_u8(16));
			px.val[1] = vzip_u8(pairs(u), pairs(v)).val[0];
			vst2_u8(out, px);
			out += 16;
		}
	}
}
