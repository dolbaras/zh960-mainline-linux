/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Гамма 2,0 кусочно-линейно: y = min_k(c_k + ((v * 32 * m_k * 2 + 32768) >> 16)), не больше 255.
 * Отклонение от floor(sqrt(v * 63,57)) — в среднем 1,2 уровня, максимум 3. Скалярная таблица строится по тем же числам.
 */
#define ZH960_GAMMA_SEGS 6
static const s16 zh960_gamma_seg[ZH960_GAMMA_SEGS][2] = {
	{ 5765, 0 }, { 1129, 13 }, { 622, 25 }, { 375, 42 }, { 246, 65 }, { 158, 100 },
};

struct zh960_neon_cfg {
	unsigned int bw;		/* ширина выхода, кратна 8 */
	u16 wr, wb;			/* баланс белого x256 */
	u8 pr, pg1, pg2, pb;		/* позиции R/G/G/B в квадрате 2x2 */
	bool hflip, rgb;
};

void zh960_neon_half(const u8 *l0, const u8 *l1, u8 *out, const struct zh960_neon_cfg *c);
