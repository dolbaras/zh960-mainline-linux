# Данные из стокового Android 7.1.2 (ядро 3.4.67), снято 2026-12-06 по `adb` (root)
Нужны как референс для драйверов mainline (в Linux этих сведений нет).
- `mtgpio_pin.txt` — `/sys/class/misc/mtgpio/pin`: режим/pull/DIN/DOUT каждого GPIO (формат `N:MODE PULL_SEL DIN DOUT PULL_EN DIR IES`, цифры подряд; для 141+ другой формат). I2C0 = GPIO84/85 mode1, I2C1 = 86/87, **I2C2 = 88/89 mode1**. Пины клавиатуры (KP) не определены.
- `interrupts.txt` — IRQ стока = номер GIC INTID; SPI для DT = INTID − 32. Дисплей `mtk_disp`: INTID 184–188, 191–193 (SPI 152–156, 159–161), `mtkfb` 189 (SPI 157); активные: 184 (8467), 185 (5824), 188 (4143), 193 (1664). `mtk-kpd` 148 (SPI 116), AFE 136 (SPI 104), M4U 137–140, Vcodec 171–172 (SPI 139–140), JPEG 173, ISP 175. Какой именно — OVL/RDMA/DSI — не сопоставлено (vblank в драйвере пока по hrtimer 61,74 Гц).
- `getevent_pl.txt`, `input_devices.txt` — `mtk-kpd` (клавиши KEY_HOME, KEY_END, **KEY_VOLUMEDOWN, KEY_VOLUMEUP**, KEY_POWER, KEY_MENU, KEY_BACK…), ACCDET (гарнитура), mtk-tpd (тач 800×1280 в нативной системе стока).
- `iomem.txt` — карта ресурсов стока.
- `dmesg_android.txt` — dmesg стока. `audio_policy.conf`, `audio_info.txt` — аудио (в Android звуковой карты ALSA нет, MTK AudDrv).
- Акселерометр: драйвер `mir3da` (MiraMEMS, i2c2@0x26), `/sys/class/misc/gsensor/direction` = **`direction = 6`** → MTK-таблица: sign {+1,−1,−1}, map {X,Y,Z}. `axis_data` стока (x=37,y=−58,z=−989 мг) = сырые регистры/4 без знака; в Linux лёжа экраном вверх сырой Z ≈ −3954. Mount matrix для iio-sensor-proxy: `1,0,0; 0,-1,0; 0,0,-1` (оси относительно родной портретной ориентации панели 800×1280).
- Android natural orientation = портрет 800×1280 (`wm size`), `ro.sf.hwrotation` не задан.

## Кнопки громкости (замер 2026-12-07)
`kp/cap_idle.txt`, `kp/cap_volup.txt`, `kp/cap_voldn.txt` — повторные чтения `/sys/class/misc/mtgpio/pin` без нажатий / при удержании VOL+ / при удержании VOL−.
- **VOL−**: GPIO **74** (mode1, выход, DIN 0→1) и **75** (mode1, вход с pull-up, DIN 1→0) — 98–102 из 102 замеров. В ночном замере они же срабатывали ровно 3 раза = 3 нажатия.
- **VOL+**: уникальный кандидат — GPIO **90** (mode1, выход; DIN меняется в 63 из 98 замеров — выборка с дрейфом относительно скана матрицы). Строка (вход) у VOL+, вероятно, общая с VOL− (GPIO 75).
- GPIO 14, 97, 98, 112, 118 меняются при **любой** кнопке — это включение экрана, не клавиатура.
- Вывод: KP-матрица на GPIO 74/75/90 (+ возможно 73/76 — mode1 выходы, не менявшиеся). Точное соответствие KROW/KCOL и индексы клавиш — по регистрам KP (0x10011000, KP_MEM) в Linux. pinctrl для MT6582 в ядре нет — режим mode1 для этих пинов придётся выставлять напрямую (GPIO-регистры 0x10005000).
