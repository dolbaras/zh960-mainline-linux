# Камеры ZH960 (MT6582) — рабочий документ

Цель: **снимать на обе камеры в Linux (Nura) и в Android (LOS/PE)**. Задача не «невозможна»: тач, звук, Wi-Fi и само ядро 7.4 тоже
когда-то не работали. Здесь — всё, что известно, и порядок работ. Обновлять по ходу.

## 1. Железо (по стоку)

| | Основная | Фронтальная |
|---|---|---|
| Сенсор | GalaxyCore **GC2355** (2 Мп 1600×1200, MIPI RAW10, 1–2 линии) | GalaxyCore **GC030A** (0,3 Мп 640×480, MIPI RAW) |
| I2C | шина **1** (0x11008000), адрес 0x78 (7 бит **0x3c**), chip-id рег. 0xf0/0xf1 = 0x23 0x55 | шина 1, адрес 0x42 (7 бит **0x21**), id 0xf0/0xf1 = см. GC030AMIPI_SENSOR_ID (0x030a?) |
| RST / PDN (стоковая `pinSet` из kd_camera_hw, вытащена из vmlinux.raw @0x9624d0) | **GPIO9 / GPIO10** | **GPIO16 / GPIO18** |
| Автофокус | нет: мотор на I2C не отвечает (см. конец файла) | — |
| EEPROM | CAM_CAL_DRV 1-0x36, dummy_eeprom 1-0x50 | |

Остальное: MCLK = GPIO122 (режим 1, CMMCLK); линии MIPI RX — пины 153..156 (на стоке режим 2 → 1 при съёмке; pad-регистры MIPI RX analog 0x10010000+0x800);
I2C1 SDA/SCL = GPIO87/86 (режим 1).

Питание (MT6323, порядок с лога стока `research/android-live/dm2.txt`): **VCAMD 1,8 → VCAMA 2,8 → VCAM_IO 1,8 → (5 мс) → VCAM_AF 2,8**; в mainline-драйвере
это `ldo_vcamd`, `ldo_vcama`, `ldo_vcamio`, `ldo_vcamaf` (в DTS добавлены).

Последовательность стока для GC2355 (дизассемблирование `kdCISModulePowerOn`, vmlinux.raw @0xc0485020):
1. PDN = 1, RST = 0 (оба как выход);
2. рельсы по порядку выше;
3. PDN = 1 → пауза → PDN = 0 → пауза → RST = 0 → RST = 1 (пауза) → I2C: сенсор отвечает, «GC2355MIPIOpen, sensor_id:2355».
Включение клоков ISP: `mt_enable_clock(CAMERA id 96)` = домен ISP (SPM) + CG_IMAGE + mux CAMTG; затем `ISP_SENSOR_FREQ_CTRL` →
`clkmux_sel(MT_MUX_CAMTG, 1)` (источник 48 МГц), MCLK 24 МГц = 48 / 2 через SENINF TG1.

## 2. Регистры и источники

Скачаны в `~/build/zh960/ref/` (вне репозитория):
- `h30t00/` — полное дерево MT6582 3.4.67: `kernel-3.4/mediatek/platform/mt6582/kernel/core/{camera_isp.c, mt_clkmgr.c, mt_spm_mtcmos.c}`, `drivers/m4u`, `drivers/smi`.
- `wiko/` — `mediatek/platform/mt6582/hardware/mtkcam/core/{drv/imgsensor/seninf_drv.cpp, seninf_reg.h, drv/isp/isp_drv.cpp, imageio/drv/cam/{cam_path_pass1.cpp,isp_function.cpp}}`, `include/mtkcam/drv/isp_reg.h` (6407 строк, карта регистров ISP).
- `cam/` — `gc2355mipi_Sensor.c/.h` (init-последовательности GC2355), `gc030amipi_Sensor.c`.

Адреса:
- SPM `0x10006000`: `ISP_PWR_CON` +0x238, `PWR_STATUS` +0x60c / `_S` +0x610, бит ISP = 5 (последовательность как у mfg-pd: PWR_ON, PWR_ON_S, ждать статус, снять CLK_DIS/ISO, RST_B, снять SRAM_PDN, ждать ACK (0x3<<12) в 0).
- IMGSYS `0x15000000`: `IMG_CG_CON/SET/CLR` +0/+4/+8, маска **0x3E1** (бит 0 LARB2_SMI, 5 CAM_SMI, 6 CAM_CAM, 7 SEN_TG, 8 SEN_CAM, 9 VENC_JPENC). **1 = закрыт**, CLR открывает.
- TOPCKGEN `0x10000000` `CLK_CFG_1` +0x50: mux CAMTG — выбор биты 26:24, выключение бит 31 (источник 1 = 48 МГц, 2 = 208 МГц).
- SENINF `0x15008000`: `TOP_CTRL` +0, `SENINF1_CTRL` +0x10, `TG1_PH_CNT` +0x300 (бит31 PCEN, бит29 MCLK_EN, [1:0] TGCLK_SEL), `TG1_SEN_CK` +0x304 (CLKCNT[21:16], CLKRS[13:8], CLKFL[5:0]).
- ISP (камера) `0x15004000..`: `CAM_CTL_EN1/EN2/DMA_EN`, `CAM_TG_*`, `CAM_IMGO_{BASE_ADDR,XSIZE,YSIZE,STRIDE,CON,CON2,CROP}`; прерывания `CAM_CTL_INT_EN` и т. п., IRQ ISP = SPI 175−32 (смотреть DTS), M4U IRQ 137–140.
- MIPI RX analog `0x10010000`+0x800 (CSI2 PHY: LDO/EN, терминация, `MIPI_RX_ANA24` калибровка из efuse 0x10206170).
- GPIO pinmux `0x10005000+0x600+(пин/5)*0x10`, 3 бита на пин (как в `zh960-board.c`).

## 3. План

1. **Пульт bring-up** — `kernel/files/wip/zh960-cam-bringup.c` (готов, собран): debugfs `/sys/kernel/debug/zh960-cam/{cmd,out}`: `pwr on/off`, `rails`, `mclk`, `pdn/rst`, `seq main|front`,
   `scan`, `rd/wr`, `peek/poke`, `pinmux`, `dump`. Требует свежего образа (в DTS добавлены регуляторы, `i2c1`, узел `camera`, pinmux 86/87).
   Ожидаемый результат шага: `seq main` печатает `GC2355 id … ВЕРНО`. Если нет — перебирать полярность PDN/RST, источник MCLK, адрес.
2. **Один RAW-кадр**: SENINF (MIPI CSI-2 RX, `SENINF1_CTRL`, `CSI2_*` в `seninf_reg.h`) + TG (`CAM_TG_SEN_MODE/GRAB_PXL/GRAB_LIN`) + IMGO DMA в физический буфер (CMA, без M4U — у M4U
   по умолчанию физическая трансляция) → дамп буфера и просмотр. Для этого сенсору нужна init-последовательность GC2355 (см. `gc2355mipi_Sensor.c`: `sensor_init`, `preview_setting`).
3. **V4L2-драйвер** (`vb2-dma-contig`) + subdev'ы сенсоров (GC2355, GC030A), media controller; прерывания кадра, режимы, экспозиция/усиление (`0x03/0x04`, `0xb1/0xb2` по драйверу GC).
4. **Userspace Linux**: libcamera (soft-ISP: дебайер, баланс белого, экспозиция) или простой конвейер; приложение камеры для Phosh (`snapshot`/`megapixels`).
5. **Android**: камера HAL (V4L2 → Camera HAL3 / `camera.v4l2`) под LOS/PE, приложение Camera2/Snap (в LOS debloat его убирал — вернуть).
6. Дальше: автофокус FM50AF (VCM по I2C), вспышки нет (проверить), JPEG-кодек не обязателен (софтверное кодирование), фронтальная камера (GC030A) — те же шаги.

## 4. Журнал

- 2026-12-20: собраны источники, найдены пины RST/PDN (дизассемблирование стокового ядра), порядок питания, регистры SPM/IMGSYS/CAMTG/SENINF; написан пульт, DTS обновлён
  (компилируется). Планшет в тот момент был в старом Fox без связи → проверка железа ждёт следующего цикла.
- 2026-12-20 (вечер): **главная камера GC2355 отдаёт настоящие кадры в память.** Цепочка проверена: питание/MCLK/I2C (id 0x23 0x55 верно; фронтальная GC030A тоже отвечает на 0x21,
  id 0x030a) → MIPI RX (1 линия, калибровка, CSI2: HSYNC_CNT=1200 строк/кадр, ошибок нет) → SENINF mux (d4 = 1600x1200) → TG1 → PAK → IMGO → буфер.
  Что мешало (две причины, обе найдены сегодня):
  1. **SRAM ISP-домена.** `SRAM_PDN` в SPM — это маска `0xf << 8` (4 банка), в пульте было `BIT(8)`, поэтому три банка оставались выключенными (`ISP_PWR_CON=0x2e0d` вместо `0x000d`).
     С выключенной SRAM TG видел кадры «никак»: `SYN_VF_DATA_EN=0`, `SOF=0`, `INT_STATUS=0`. Исправлено; урок: **после включения домена проверять `ISP_PWR_CON & 0xf00 == 0` и `& (3<<12) == 0`**.
     (Когда будет настоящий драйвер — это делает `mtk-pm-domain`/`scpsys`: у ISP-домена в mt6582 должен быть `sram_pdn_bits = GENMASK(11, 8)`, `sram_pdn_ack_bits = GENMASK(13, 12)`.)
  2. **Полярность синхронизации на SENINF1_CTRL.** Для CSI-2 работает **VSYNC_POL=1 (бит 9), HSYNC_POL=0 (бит 10), HSYNC_MASK (бит 7) = 0** → `SENINF1_CTRL=0x86df0200`.
     Вендорное 0x600 (оба бита) даёт TG мусор: TG видит строки шириной 1363 (это «бланкинг», инверсия 1600), в буфер приходят константы.
     При 0x000 TG вообще не стартует кадр (`FRMSIZE=1`).
  Итог: `seq main` → `csi main 1 0x14` → `stream 1` → `cap 1600 1200 10 8` (flags: 8 = не гасить VF; для явной полярности `0x4000|(pol<<12)`), `FRMSIZE_ST=0x064004b1` (1600 x 1201),
  `INT_STATUS=0x1000040f` (PASS1_TG1_DON + FBC_IMG_DONE), буфер заполнен целиком.
  **Формат IMGO для RAW10 — биты подряд little-endian (pack10b), 2000 байт на строку из 1600 пикселей**, а не MIPI-упаковка 4-в-5. Конвертер: `scripts/cam_raw2png.py f.raw out.png 1600 1200 pack10b bggr 2000`.
  Первый кадр тёмный (средний уровень ~1.5 из 1023; при усилении `0xb6=3,0xb1=3,0xb2=0xf0` ~5.5 — яркость реагирует на усиление, значит тракт живой, виньетирование видно): планшет лежал
  задней камерой вниз. Нужна проверка на освещённой сцене (см. чек-лист в конце дня).
  Ещё из этого цикла: сброс ISP вендорным способом (`SW_CTL`: 1,5,4,0), DB_LOAD_DIS и прочие догадки **не нужны**; от `SENINF_TOP_CTRL`/`TG1_PH_CNT` результат не зависит.
- 2026-12-20 (позже): **проверка формата тест-паттерном сенсора** (`wr 0x3c 0x8b 0xb2`, GC2355): цветные полосы декодируются безупречно как `pack10b` + `bggr`
  (`research/camera/gc2355_testpattern_1600x1200_bggr.png`) — нет потерь строк/пикселей, порядок байер BGGR верный. Значит тракт сенсор→MIPI→SENINF→TG→PAK→IMGO→память исправен и формат понят.
  **Фронтальная камера GC030A** (1 линия, 640x480, `stream front` + `csi front 1 0x14`, LNMUX 0x1b) тоже даёт кадр с первого запуска (`FRMSIZE=0x028001e1`, 800 Б/строка),
  таблицы — `kernel/files/wip/gc030a-regs.h` (сгенерированы из `gc030amipi_Sensor.c`, NO_MIRROR: `0x17=0x54`, `0x92=0x01`, `0x94=0x01`).
  Усиление сенсоров отзывается (`0xb6/0xb1/0xb2`): средний уровень 1.5→5.5 (main) и 0.9→8.1 (front) в тёмной комнате/камеры в стол.
- 2026-12-20 (вечер): **V4L2-драйвер `kernel/files/wip/zh960-camera.c` работает.** `/dev/video0`, два входа (`VIDIOC_S_INPUT`: 0 тыловая GC2355, 1 фронтальная GC030A),
  vb2-dma-contig (MMAP/DMABUF/read), форматы: YUYV и RGB24 (половинное разрешение 800x600 / 320x240, программный ISP — дебайер 2x2, баланс белого «серый мир», гамма ≈2,0),
  SBGGR10 (16 бит, полное 1600x1200 / 640x480). Органы управления: AUTOGAIN (AE по среднему G, шаг с демпфированием), EXPOSURE, GAIN (общее усиление x64: выдержка до
  предела, потом аналоговый 0xb6 и цифровой 0xb1/0xb2), AUTO_WHITE_BALANCE, HFLIP/VFLIP (программные). Питание и поток сенсора включаются на STREAMON, выключаются на STREAMOFF.
  Покадровый однократный захват (TG1 single-shot → IMGO в когерентный буфер → копия в кэшируемый буфер → обработка CPU): **≈3,3 кадра/с (тыловая, YUYV/RGB 800x600), ≈5 кадров/с (фронтальная)**.
  Проверка: тест-паттерн сенсора (`/tmp/i2cw 1 0x3c 0xfe 0x00 0x8b 0xb2` во время потока) — цвета и геометрия верны во всех трёх форматах. На тёмной сцене AE доходит до предела (выдержка 480, усиление ≈22x),
  средний уровень 0→9/1023: датчик живой, сцена просто чёрная (планшет лежал камерами в стол/в темноте) → **нужна проверка на освещённой сцене**.
  Загружать ВМЕСТО `zh960-cam-bringup` (оба привязываются к одному узлу DT): `rmmod zh960_cam_bringup; modprobe videodev videobuf2_v4l2 videobuf2_dma_contig; insmod zh960-camera.ko [debug=1]`.
  Тестовые утилиты: `scripts/camtools/v4l2grab.c` (захват N кадров, последний — в файл), `scripts/camtools/i2cw.c` (запись регистров сенсора по /dev/i2c-1 во время потока);
  конвертер `scripts/cam_rgb2png.py in.raw out.png 800 600 rgb|yuyv`. Сборка утилит: `arm-linux-gnueabihf-gcc -O2 -static`.
  Не сделано: автофокус FM50AF (I2C 0x18), порядок Байера/ориентация фронтальной по реальной сцене (сейчас BGGR как у тыловой), ориентация (HFLIP/VFLIP) под реальную установку модулей,
  ускорение обработки (NEON, 2 буфера), перенос в `drivers/media/platform/mediatek` с настоящим pm-domain, Android-HAL.
- 2026-12-20 (вечер, итог): **камера работает в Android LOS — живой предпросмотр и фото в приложении Camera2.** Путь: V4L2 `zh960-camera` (2 узла: `/dev/video0` тыловая, `/dev/video1` фронтальная) →
  внешний камерный HAL Android 9 (`android.hardware.camera.provider@2.4-external-service` + `-impl`, `camera.device@3.4-external-impl`) → CameraService (API1/API2) → Camera2.
  Что пришлось сделать (всё в репозитории, применяется `scripts/a9_link.sh` → `scripts/a9_patch_camera.py`, `android9/device/jlinksz/zh960`, `android9/overlay`):
  1. HAL принимает только MJPEG → патч: принимать `V4L2_PIX_FMT_YUYV` и конвертировать `libyuv::YUY2ToI420` (драйвер отдаёт YUYV/RGB24/SBGGR10, JPEG-кодека в железе нет).
  2. Идентификаторы камер у внешнего провайдера — путь `/dev/video0`; Camera2 кладёт id в имя файла настроек → слэш роняет приложение. Патч: id `0`/`1`; лицо камеры по номеру узла (0 — BACK, 1 — FRONT), иначе EXTERNAL.
  3. CameraService (API1) отбрасывает размеры предпросмотра медленнее 29,97 к/с → список пуст, `Camera2Client` не поднимается. Патч порога `MIN_PREVIEW_RECORD_FPS = 1.0`.
  4. Нужны: `android.hardware.camera.provider@2.4-impl` (passthrough для `external/0`), запись в `manifest.xml` (`external/0`), разрешения `android.hardware.camera{,.front}.xml`, `ueventd` (`/dev/video* 0660 system camera`),
     `media_profiles_V1_0.xml` (без него Camera2 падает в `getNextSupportedVideoQualityIndex`), `external_camera_config.xml` (ограничивает размеры: тыловая до 800x600, фронтальная до 640x480; полное 1600x1200 даёт ~2 к/с).
  5. gralloc minigbm (`overlay/external/minigbm/mt6582.c`): разрешить флаги CAMERA_WRITE/READ и видеокодеков для линейных буферов, BLOB (JPEG, R8 шириной в размер буфера, высота 1) без выравнивания высоты (16 МБ вместо 1 МБ).
  6. Модули ядра в Android грузит служба `zh960_camera_mods` (`init.zh960.rc`, по `sys.boot_completed`) из rootfs Linux `/hostdata/linux/nura/lib/modules/*/extra/zh960-camera.ko` (деплой — `nura_deploy_modules.sh`).
  Проверка без освещения: параметр модуля `testpattern=1` подставляет программные цветные полосы (в Android: `echo 1 > /data/local/tmp/camtest; setprop ctl.start zh960_camtest`, выключить — `0`). Предпросмотр и JPEG 800x600 (EXIF: ZH960 / Jlinksz) с полосами — идеальные
  (`research/camera/android_camera2_testpattern_photo.jpg`). Живой сенсор в Android показывает тёмную сцену (снимок камерой вниз / в тёмной комнате) — **освещённую сцену должен проверить пользователь**.
  Скорость: предпросмотр 800x600 ≈ 5 к/с; ограничение — покадровый однократный захват TG (≈200 мс на кадр, ждёт следующего SOF). Идея на будущее: непрерывный режим с кольцом буферов (FBC).
  Не сделано: автофокус FM50AF (I2C 0x18), запись видео (кодек программный, профили есть), ориентация сенсоров (SENSOR_ORIENTATION=0 для обеих — проверить снимком), вспышки нет.
- 2026-12-24: скорость — тыловая 19 к/с, фронтальная 27 к/с (NEON, 4 потока, 2 линии MIPI, PLL сенсоров); подробности и параметры модуля — STATUS п. 71. Сборка: `zh960-camera.c` + `zh960-camera-neon.c` → один `zh960-camera.ko` (`build_wip_modules.sh`); на планшете нужен `videobuf2-vmalloc`.


## Автофокуса нет (проверено 2026-12-24)
При потоке с тыловой камеры (vcamd/vcama/vcamio/vcamaf включены, VCAM_AF 2,8 В) на шинах I2C 0–2 отвечают только 0x40, 0x3c (GC2355) и 0x26 (акселерометр): мотора объектива (FM50AF 0x0C/0x18, BU6424AF) нет — модуль с фиксированным фокусом. Записи стока «FM50AF 1-0x18» — это общая board-info платформы, а не железо.
