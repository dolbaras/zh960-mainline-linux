/* LD_PRELOAD-заглушка для запуска стокового GPS-движка (mnld / libmnlp_mt6582) в chroot без службы свойств Android.
 * Без persist.mtk.wcn.combo.chipid движок не определяет чип, заливает прошивку DSP от другого чипа, и DSP молчит.
 * Сборка: arm-linux-gnueabihf-gcc -shared -fPIC -nostdlib -fno-builtin -O2 -o libzh960stub.so zh960_gps_stub.c */

static int same(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

/* замена property_get из libcutils: PROPERTY_VALUE_MAX = 92 */
int property_get(const char *key, char *value, const char *def)
{
	const char *v = def ? def : "";
	int n = 0;

	if (same(key, "persist.mtk.wcn.combo.chipid"))
		v = "0x6582";
	else if (same(key, "service.nvram_init"))
		v = "Ready";
	while (v[n] && n < 91)
		value[n] = v[n], n++;
	value[n] = 0;
	return n;
}

int property_set(const char *key, const char *value)
{
	return 0;
}

/* libmnlp_mt6582 берёт этот символ из mnld */
int mtk_gps_sys_agps_disaptcher_callback(void *a, void *b)
{
	return 0;
}
