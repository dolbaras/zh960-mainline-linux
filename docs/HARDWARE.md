# ZH960 (MT6582) — справочник по железу (подтверждённые факты)

## SoC / память
- MT6582: 4×Cortex-A7, Mali-400 MP2, RAM ≈ 1 ГБ (0x80000000–0xbfffffff; Android показывает подделку 6 ГБ/6 ядер).
- Зарезервировано (DT): consys 0xbb000000 (1 МиБ), LK 0xbc000000 (24 МиБ), lk_gap 0xbe200000, **framebuffer LK 0xbe300000** (29 МиБ; логотип). CMA 64 МиБ @0xb7000000 (буферы дисплея/GPU — 0xb7100000…0xb77xxxxx).
- Highmem с 0xaf800000: `/dev/mem` не читает.
- eMMC Toshiba 016G92: физ. адрес в Linux = адрес Android + 0xb80000; recovery-слот Android 0x2d80000 = 0x3900000 в Linux.

## Прерывания
Номер в Android `/proc/interrupts` = GIC INTID; SPI для DT = INTID − 32.
| Блок | SPI |
|---|---|
| таймер | 112 (в DT `timer@10008000`) |
| pwrap | 115 · RTC без IRQ |
| I2C0/1/2 | 44 / 45 / 46 |
| MSDC0 | 39 |
| BTIF / tx dma / rx dma / wakeup | 50 / 71 / 72 / 185 |
| Wi-Fi HIF | 184 |
| Mali gp / pp0 / pp1 + MMU | 170 / 172 / 174, MMU 171 / 173 / 175 |
| musb | 32 |
| **дисплей `mtk_disp`** (Android) | INTID 184–188, 191–193 → SPI 152–156, 159–161; `mtkfb` SPI 157; активные 184, 185, 188, 193 (какой чей — не сопоставлено) |
| mtk-kpd | SPI 116 · AFE SPI 104 · M4U SPI 105–108 · Vcodec SPI 139–140 · JPEG 141 · ISP 143 |

## Дисплей (DISP, база 0x14000000)
Путь: OVL → COLOR → BLS → RDMA (direct link) → DSI → мост ICN6201 (i2c2 0x2d) → панель `i107_feixinboe_dsi_vdo` 800×1280, 61,74 Гц (параметр LK `fps=6174`), физ. 135×216 мм. Панель по природе **портретная**; Android natural = портрет.
| Блок | База | Что известно |
|---|---|---|
| MMSYS | 0x14000000 | CG_CON0 +0x100 (все клоки открыты LK) |
| OVL | 0x14007000 | EN +0x0c, INTEN +0x04, INTSTA +0x08, SRC_CON +0x2c (L0..L3 = бит 0..3), L2: CON +0x70 (`0x40FF` = XRGB8888, `0x1000` = RGB565), SRC_SIZE +0x78, OFFSET +0x7c, ADDR +0x80, PITCH +0x84; L3: CON +0x90, ADDR +0xa0 (0xBE4F4000, второй буфер LK); ROI 0x05000320 = 800×1280. **Регистры теневые — писать только под MM_MUTEX0.** |
| RDMA | 0x14008000 | прямая линия (MEM_START_ADDR=0), INT_EN 0x3F |
| WDMA | 0x14009000 | не используется |
| BLS | 0x1400A000 | EN +0 (бит16 = PWM_EN), PWM_DUTY +0xA0 (10 бит), DEBUG +0xB0 (3 = заморозка обновления); DUTY_RD +0x200 всегда 0x3FF — бесполезен. **Регистры теневые: применяются только при освобождении MM_MUTEX, в MOD которого есть BLS (бит 9)** — у стока MUTEX3 (MOD=0x200, SOF=0 single); наш драйвер `mt6582-bls-backlight.c` делает так же. Выход ШИМ — пад **GPIO90, MODE1 = DISP_PWM** (`mediatek/dct/MT6582.fig`) |
| COLOR / DSI | 0x1400B000 / 0x1400C000 | настроены LK, не трогаются |
| MM_MUTEX | 0x1400E000 | MUTEXn: EN +0x20+0x20n, LOCK +0x24+0x20n (запись 1 = захват, ждать бит 1; 0 = применить), RST +0x28+0x20n, MOD +0x2C+0x20n (бит 9 = BLS), SOF +0x30+0x20n; INTSTA +0x04. MUTEX0 (MOD 0x488) — OVL, драйвер DRM; MUTEX3 (0x1400E080) — BLS |
| SMI | 0x14010000 / 0x14011000 | — |
Форматы OVL CLRFMT: RGB888=0, RGB565=1, ARGB8888=2, PARGB=3, xRGB8888=4; RGB_SWAP — бит 25.
Раздел `logo`: заголовок MTK 512 байт (магия 0x58881688), zlib-блоки RGB565; набор 1280×800: 0 = MEDIATEK+Android, 1 = «разряжена», 2 = батарея с молнией, 3 = «Error plug out charger», 25–35 кадры заряда, 37 = «100%», 38 = Loading.

## GPU
Mali-400 MP2 @0x13010000 (gp/pp0/pp1, L2 0x13011000), конфиг G3D_CONFIG 0x13000000 (затвор MFG_CG: SET +4, CLR +8, бит 0). Питание MFG — SPM 0x10006000: PWR_CON +0x214, PWR_STATUS +0x60c/+0x610 (бит 4 = MFG; бит 3 = DISP), SRAM ACK бит 12. Драйвер домена — `kernel/files/mt6582-mfg-pd.c`.

## Таймеры (проверено 2026-12-09)
- GPT 0x10008000 (SPI 112): mainline `timer-mediatek` берёт GPT1 (clockevent) и GPT2.
- ARM generic timer CA7: **системный счётчик стоит (CNTPCT = 0), пока не включён GPT6** (`0x10008060 = 0x31`, как у MT6589/MT8127 в `arch/arm/mach-mediatek/mediatek.c`; для MT6582 — патч 0008). После этого 13,00 МГц, CNTFRQ = 0 (частота задаётся в DT). Ядро работает в **secure SVC** → таймер PPI 13 (`sec-phys`, irq 29), как у стока (`ca7_timer.c`).
- Результат: clocksource `arch_sys_counter`, sched_clock 56 бит, per-CPU oneshot → high-res таймеры и NO_HZ_IDLE (раньше — только общий mtk-clkevt в широковещательном периодическом режиме, 10 мс).

## eMMC (MSDC0)
Источник клока 200 МГц (CLK_CFG_2[26:24] = 1; в стоке hclks {200M,…}); DT `max-frequency = 50 МГц` (HS52) → чтение 41 МБ/с (на 12,5 МГц было 11 МБ/с). Контроль целостности — `research/calib/emmc_md5_12M.txt` (MD5 64 МБ по смещениям 200 и 1000 МБ совпадают). Зависание CPU3 «на 50 МГц» 2026-12-09 было вызвано не eMMC, а initramfs без `ROOTFS_BOOT` (система не монтировала rootfs).

## PMIC MT6323 (pwrap 0x1000d000)
- Регуляторы/RTC/poweroff — mainline mfd + патч 0005; **IRQ pwrap не используются** (шторм int=0x2 → бит 1/2 маскируются).
- **RTC** (база 0x8000, TC_SEC +0x0a … TC_YEA +0x16): прошивки MTK (preloader/LK/ядро стока, `mtk_rtc_common.c`: `RTC_MIN_YEAR 1968`) хранят **год − 1968**; mainline `rtc-mt6397` — год − 1900 с переносом диапазона (отсюда «2086» при загрузке после Android, а Android после Linux видел бы 2094). Патч 0007 + свойство DT `mediatek,year-base-1968`: диапазон 1968–2095, разметка как у стока. Сырые регистры читаются через `dd if=/sys/kernel/debug/regmap/1000d000.pwrap/registers bs=11 skip=$((0x8000/2)) count=12`.
- Зарядка: CHR_CON0..23, chrwdt (пинг каждые 2 с), CS_VTH по таблице, AUXADC (BATSNS ch7, ISENSE ch6, VCDT ch4, BATON ch5).
- Кнопки: `CHRSTATUS` 0x142: бит1 = PWRKEY, бит2 = HOMEKEY (0 = нажата), опрос 40 мс.

## GPIO / pinmux
Банки по 16 пинов, шаг 0x10: DIR +0x0, PULLEN +0x100, PULLSEL +0x200, DOUT +0x400, DIN +0x500, MODE +0x600+(пин/5)*0x10 (3 бита на пин), IES +0x900.
Из стока (`research/android-dump/mtgpio_pin.txt`): I2C0 = GPIO 84/85, I2C1 = 86/87, **I2C2 = 88/89** (mode 1), RST тача = GPIO14. Пины клавиатуры (KP) не определены.

## I2C
| Шина | База | Устройства |
|---|---|---|
| i2c0 | 0x11007000 | **Silead GSL1680 @0x40** (reset GPIO14, питание vgp1 2,8 В; `clock-div=1`, 300 кГц; polling) |
| i2c1 | 0x11008000 | камеры (HM8005, FM50AF, CAM_CAL) |
| i2c2 | 0x11009000 | **акселерометр MiraMEMS da217-класса @0x26** (WHO_AM_I 0x13 в рег. 0x01; mainline `da217`), ICN6201 @0x2d; остальные адреса (0x0f, 0x13, 0x19) не отвечают |

## Тачскрин
Сырые оси (в альбомном виде, X вправо, Y вниз): X 0…1600, Y 0…900; углы TL (22,31), TR (1493,24), BL (9,859), BR (1548,865), центр (797,481).
Для phoc нужна система координат панели (портрет): DT `touchscreen-size-x=1600`, `size-y=900`, `touchscreen-inverted-x`, `touchscreen-swapped-x-y` (u = rawY, v = 1600 − rawX). Остаточная ошибка (до ~20 px у краёв: масштаб +1…2 % и сдвиг) снята калибровкой по 20 точкам 2026-12-09 (`research/calib/`: `calib.py` — GTK3-приложение с крестиками, `run1.txt` — результаты) → udev `LIBINPUT_CALIBRATION_MATRIX="1.0168 -0.0071 -0.0081 0.0172 0.9904 -0.0200"` (`90-zh960-touch.rules`; матрица в нормированных координатах панели после поворота DT). Прошивка GSL1680 вариант id48 (`DFL_107a_M`), 42 варианта в `touch-fw/`. Чип читается кусками по 22 байта, NACK на команду сброса 0xE0=0x88 игнорируется.

## Акселерометр
Сырые значения: 14 бит, выровнены влево (>>2 = мг·4); лёжа экраном вверх Z ≈ −3954 (= −1 g).
Сток: `direction = 6` (MTK sign {+1,−1,−1}, map X,Y,Z) → mount-matrix для iio-sensor-proxy: `1,0,0; 0,-1,0; 0,0,-1` (оси относительно портретной панели).

## Батарея
Li-ion, CV 4,2 В; SOC (грубо, по напряжению): 3300→0, 3400→2, 3500→6, 3600→12, 3650→20, 3700→30, 3750→40, 3800→50, 3860→60, 3920→70, 4000→80, 4100→90, 4200→100. Конец заряда: Vbat ≥ 4150 мВ и I < 150 мА либо 30 мин при ≥ 4180 мВ.

### Напряжение окончания заряда (CHR_CON3[4:0], `VBAT_CV_VTH` стока)
Проверенные стоком коды: 4,20 В → 0, 4,15 → 28, 4,10 → 17, 4,05 → 16, 4,00 → 23, 3,90 → 22, 3,85 → 21, 3,80 → 20. **Код 15 = 2,2 В — не использовать.**
Драйвер `mt6323-charger` отображает `charge_control_end_threshold` на эти коды (100/95/90/85/80/70/60 % → 4,20…3,85 В). Зарядник линейный, без power-path: если CV ниже
напряжения батареи, нагрузку питает батарея, пока не дойдёт до CV, затем зарядник держит её «в плаву» и сам несёт нагрузку (`current_now` ≈ ток системы 0,4–0,5 А).

## Клавиатура KP (не подключена)
Контроллер 0x10011000 (клок INFRA_KP, SPI 116); mainline `mt6779-keypad` совместим по регистрам. Нативные коды: HOME, END, VOLUMEDOWN, VOLUMEUP, POWER, MENU, BACK. **Читать регистры до включения клока нельзя — подвешивает шину.**

## Connsys (Wi-Fi/BT)
Домен CONN (`mt6582-conn-pd.c`), модули `connsys/` под ядро 7.4, прошивки/NVRAM `connsys-fw/`; запуск `zh960-connsys` (openrc).

## Кнопки громкости (KP) — замер 2026-12-07
VOL− = GPIO 74 (col, выход) + GPIO 75 (row, вход pull-up), mode1. ~~VOL+ = GPIO 90~~ — **ошибка**: GPIO90 в mode1 = DISP_PWM (подсветка); VOL+ = HOMEKEY PMIC, подтверждено пользователем 2026-12-09. Детали и сырые данные — `research/android-dump/README.md`, `research/android-dump/kp/`. Нужно: подтвердить KROW/KCOL и индексы по KP_MEM в Linux, выставить mode1 прямой записью в GPIO-регистры (pinctrl MT6582 в ядре нет), затем DT `mediatek,mt6779-keypad`.

### Кнопки громкости в Linux (замер 2026-12-07, ядро с узлом `keypad@10011000`)
- KP IP (0x10011000, клок CLK_INFRA_KP, IRQ SPI 116 edge) — **старая версия**: `KP_STA`(0x00, =1 при нажатии), `KP_MEM1..4` (0x04..0x10) — по **16 значащих бит** (в покое `0000ffff`), `KP_MEM5` (0x14) — 8 бит (`ff`), итого 72 клавиши = 8 строк × 9 столбцов; нажато = бит 0. `KP_DEBOUNCE` 0x18; `KP_SEL`(0x20) не удерживает значение (всегда 0). Драйвер `mt6779-keypad` рассчитан на 32 бита в MEM и даёт мусор (при любом нажатии «нажаты» биты 0,9,18,…,63) — **для MT6582 нужен свой драйвер** (опрос MEM по IRQ, бит n = клавиша n; 16 бит на регистр).
- **VOL−**: MEM1=fdfe, MEM2=f7fb, MEM3=dfef, MEM4=7fbf (т.е. биты 0,9,18,27,36,45,54,63 = «колонка 0» по всем строкам); GPIO 74 DIN 0→1 и GPIO 75 DIN 1→0 (стационарно).
- **VOL+**: в KP_MEM и в DIN всех GPIO не меняется (кроме шума GPIO 84 = I2C SDA) при удержании — линия не найдена: пины в mode 1 из дампа Android (72–79, 90) включены, значит VOL+ на других пинах (кандидаты — остальные mode‑1 пины дампа Android: 21–24, 28, 60–67, 94–100) или нужно иное включение. Следующий шаг: переключать mode1 на группах кандидатов и сравнивать DIN.
- Сканирование GPIO из Linux: `/dev/mem` (python mmap) читает `0x10005500 + 0x10*i` — DIN (16 пинов на регистр: пин = 16*i + бит); MODE — `0x600 + (pin/5)*0x10`, 3 бита на пин (так делает `zh960-board.c`).
- Узел `keypad@10011000` в DTS пока включён и шумит (F1/F4/F7 при VOL−) — заменить своим драйвером или поставить `status = "disabled"`.

## Звук (снято со стока 2026-12-07, реализовано в `kernel/files/mt6582-afe.c`)
- Стоковый драйвер `AudDrv` (`/dev/eac`) даёт ioctl `GET_AUDSYS_REG`/`GET_ANAAFE_REG` (чтение регистров AFE и PMIC без ручного включения клоков). Инструмент `research/android-dump/audio/audregs.c` (статический ARM, `adb push` в `/data/local/tmp`): `audregs dump` — полный снимок. Исходники стокового драйвера: `github.com/ubports/kernel_vegetahd`, `mediatek/platform/mt6582/kernel/drivers/sound/` (регистровая карта AFE `AudDrv_Afe.h`, PMIC `mach/upmu_hw.h`).
- Снимки: `research/android-dump/audio/idle.txt` (простой) и `play_speaker_44k_mono.txt` (воспроизведение рингтона через TotalCommander; mediaserver, поток music, устройство SPEAKER 0x2), `gpio_idle.txt`/`gpio_act.txt`.
- Тракт: DRAM/SRAM → AFE DL1 (`AFE_DL1_BASE/END`, IRQ_CNT1 = 2048 кадров) → `AFE_CONN1=0x00200000`, `AFE_CONN2=0x40` (I05→O03, I06→O04) → ADDA DL_SRC2 (`0x108=0x73001803`, `0x10c=0xf74f0000`, `0x124=1`) → PMIC ABB (`0x4000=1, 0x4002=9, 0x4006=0x02bf, 0x4008=0x0298, 0x4014=1, 0x4016=0x0303`) → ЦАП/буферы наушников MT6323 (`AUDTOP_CON4 0x708 = 0x007c` вкл., `0x70a` усиление [15:12]=L, [11:8]=R, нижний байт 0x14, `0x70c = 0xf5ba`, `0x700 = 0x7012`).
- `AFE_DAC_CON0` при воспроизведении = `0x3003` (AFE_ON | DL1_ON | RETM-биты 12,13); `AFE_DAC_CON1` низкие 4 бита — код частоты: **9 = 44.1 кГц** (8 кГц=0, 11.025=1, 12=2, 16=4, 22.05=5, 24=6, 32=8 — по аналогии, не подтверждено); `AFE_IRQ_MCU_CON = 0x91`; `AUDIO_TOP_CON0 = 0x60004000` (AFE включён).
- Динамик планшета = внешний усилитель, **GPIO 119** (выход): высокий уровень при воспроизведении (в Linux пин уже выход, DOUT=0). Регистры PMIC SPK_CON (0x52–0x6a) стоком не используются.
- Клоки PMIC: `TOP_CKPDN1` бит 8 (RG_AUD_26M_PDN) очистить, `TOP_CKPDN2` бит 7 (AUD26M_DIV4) очистить, `TOP_CKPDN0` бит 0 (CLKSQ_EN_AUD) = 1; клок SoC — затвор INFRA_AUDIO (бит 5), без него обращение к 0x11220000 подвешивает шину.
- IRQ AFE: SPI 104 (GIC 136), уровень low. Не реализовано: запись (UL, микрофон), частоты кроме 44.1 кГц, детект наушников (ACCDET), SRAM-буфер DL1 (сток держит 16 КБ в SRAM 0x11221000, мы используем DRAM).

## USB OTG (2026-12-17)
Источник: дизассемблирование стокового `vmlinux` (`mt65xx_usb20_vbus` @0xc0556120: `mt_set_gpio_mode/out(0x8000000c)`; чтение ID `mt_get_gpio_in(0x80000011)`) и `research/android-dump/mtgpio_pin.txt`.
- **VBUS** = GPIO12: режим 0 (GPIO), выход, `DOUT=1` — 5 В на разъёме (без OTG: DOUT=0).
- **ID** = GPIO17: режим 4 (EINT), вход, подтяжка вверх, `DIN=0` — OTG-кабель (хост), `DIN=1` — обычный режим.
- Роль PHY: `U2PHYDTM1` (phy+0x6c/0x6d): бит 1 байта 0x6d = FORCE_IDDIG, бит 1 байта 0x6c = RG_IDDIG (0 = хост), как в mtk-tphy; у стока те же регистры упоминаются в сообщении «let PHY resample VBUS».
- GPIO-банки: по 16 пинов, шаг 0x10 (DIR 0x000/0x004/0x008, DOUT set/clr 0x404/0x408, DIN 0x500; банк 1 — +0x10).
- ACCDET (джек наушников) в MT6323: регистры 0x077A..0x079A (CTRL 0x77C, STATE_SWCTRL 0x77E, PWM/DEBOUNCE 0x780..0x78C, IRQ_STS 0x790, CONTROL_RG 0x792, STATE_RG 0x794), тактирование/сброс — TOP_CKPDN 0x108..0x10C бит 9, TOP_RST_ACCDET 0x114..0x118 бит 4 (`reg_accdet.h` из ref/vegetahd). Аналоговый тракт HP — не описан (нужен дамп).
