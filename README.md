# Jlinksz ZH960 (MediaTek MT6582) — mainline Linux 7.4 + Nura и Android 9

**[Русский](#русский) · [English](#english)**

---

## Русский

Планшет **Jlinksz ZH960** (SoC **MT6582**, 4×Cortex-A7, Mali-400 MP2, 1 ГБ ОЗУ, eMMC 16 ГБ, экран 800×1280) на
**mainline Linux 7.4-rc5**. На одном ядре работают две системы:

- **Nura** (postmarketOS/Alpine) — основная: планшет с **Phosh** или «сервер + панель» с Home Assistant;
- **Android 9** (**LineageOS 16.0**) — загружается по требованию из тех же разделов eMMC.

Ядро — mainline с небольшим числом патчей и собственными драйверами. Авторы: **Dolbaras**, при участии Claude
(Anthropic). Состояние на **30.12.2026**, образ ядра **#145**.

> ⚠️ Проект для энтузиастов. Скрипты переразмечают область данных eMMC, пишут в слот `recovery` и `misc` и удаляют
> стоковый Android. Раздел `boot` и защиту от записи не трогайте. Перед экспериментами сделайте полный бэкап eMMC
> (`scripts/dump_emmc.sh`); для аварий держите под рукой `mtkclient`.

### Что работает

✅ работает и проверено · 🟡 сделано, проверено не полностью · ❌ нет

| Функция | Linux (Nura) | Android 9 | Примечания |
|---|:-:|:-:|---|
| Загрузка, выбор системы | ✅ | ✅ | по умолчанию Linux; `zh960-bootmode` |
| Recovery | ✅ | ✅ | VOL+ — OrangeFox 12.1, VOL− — аварийное меню ([RECOVERY](docs/RECOVERY.md)) |
| Экран, подсветка, GPU | ✅ | ✅ | KMS-драйвер `mt6582-ovl-drm`, `lima`; в Android `drm_hwcomposer` + `minigbm`, Skia GL. GTK4 в Linux рисует программно (Mali-400 — только GLES 2.0) |
| CPU 4×Cortex-A7 до 1300 МГц | ✅ | ✅ | датчик температуры SoC и троттлинг |
| Тач GSL1680, поворот | 🟡 | 🟡 | калибровка общая для обеих систем |
| Wi-Fi / Bluetooth | ✅ / 🟡 | ✅ / 🟡 | MT6627; сопряжение и звук по Bluetooth не проверены |
| Звук: динамик, микрофон | ✅ | ✅ | наушники определяются, звук в них на слух не проверен |
| Камеры GC2355 + GC030A | 🟡 | 🟡 | свой V4L2-драйвер и программный ISP, в Android — Camera2; ~19 и ~27 к/с; на свету не проверены, автофокуса нет ([CAMERA](docs/CAMERA.md)) |
| GPS | 🟡 | 🟡 | чип и движок работают, приём на улице не проверен; нужны файлы движка из стока |
| FM-радио | 🟡 | 🟡 | станции находит, звук не проверен |
| Сон (s2idle) | ✅ | ✅ | будят кнопка и будильник RTC; расход во сне не измерен |
| Батарея, зарядка | ✅ | ✅ | ограничение заряда для работы 24/7 |
| Модем | 🟡 | 🟡 | **только 2G**: загружается, видит сеть; с SIM-картой не проверен; мобильного интернета и звука звонков нет |
| USB-host (OTG), SD, exFAT | 🟡 | 🟡 | настроены, на живых носителях не проверены |
| Home Assistant | ✅ | — | Core + Mosquitto на планшете, нативная панель `zh960-panel` и веб-интерфейс |
| 3G | ❌ | ❌ | 3G-прошивка модема не проходит проверку аппаратного варианта чипа |
| Аппаратное видео | ❌ | ❌ | кодеком управляет закрытая библиотека; декодирование программное (720p H.264 тянет, 1080p нет) |

Подробности, ловушки и что именно проверялось — в [`docs/STATUS.md`](docs/STATUS.md).

### Модем (SIM)
Драйвер CCCI (`modem/`, перенос GPL-кода MediaTek) — загружаемый модуль, образ ядра менять не нужно. Служба
`zh960-modem` запускает **2G-прошивку из стока**, выбирает SIM-слот с картой (второй слот с картой не проверялся) и
даёт порт `/dev/wwan0at0`: в Linux с ним работает ModemManager, в Android — `rild` со штатным `reference-ril`
(две ошибки AOSP исправляются в `scripts/a9_link.sh`). Прошивка модема, `ccci_fsd` и NVRAM берутся из вашего стока.

### Два режима интерфейса Linux
- **планшет** — Phosh с экраном блокировки;
- **сервер + панель** — только `phoc`, экранная клавиатура и панель Home Assistant на весь экран.

Переключение: `zh960-mode server|tablet|status` (пакет [`zh960-ui-kiosk`](nura/aports/zh960-ui-kiosk)).

### Сборка
```bash
git clone https://github.com/dolbaras/zh960-mainline-linux && cd zh960-mainline-linux
scripts/sh6.sh 'uname -a'                       # ssh на планшет по ключу (USB или Wi-Fi)
# ядро: сборка образа, модули, запись (порядок важен: модули должны совпадать с образом)
scripts/build_test_boot.sh && scripts/nura_deploy_modules.sh && scripts/flash_from_linux.sh
# пакеты Nura — нативно на планшете
scripts/nura_build_pkgs_on_tablet.sh --install device-jlinksz-zh960
# Android 9 (Ubuntu 18.04 в bwrap, без root и docker)
scripts/a9_sync.sh los && scripts/a9_build.sh los
scripts/a9_deploy_parts.sh los vendor system    # заливка разделов из Linux, с докачкой
```
Всё собирается в `~/build/zh960/` (путь без пробелов); исходники ядра, AOSP и кросс-компилятор — на вашей стороне.
Свой открытый SSH-ключ положите в `rootfs-overlay/root/.ssh/authorized_keys`. Разметка eMMC — [`docs/LAYOUT.md`](docs/LAYOUT.md).

### Что в репозитории
- [`docs/`](docs) — [STATUS](docs/STATUS.md), [PLAN](docs/PLAN.md), [HARDWARE](docs/HARDWARE.md) (регистры, IRQ),
  [ANDROID9](docs/ANDROID9.md), [LAYOUT](docs/LAYOUT.md), [RECOVERY](docs/RECOVERY.md), [CAMERA](docs/CAMERA.md), [HISTORY](docs/HISTORY.md);
- [`kernel/`](kernel) — DTS, патчи mainline и свои драйверы (дисплей, подсветка, звук, зарядка, камера, частоты, сон);
- [`connsys/`](connsys) — Wi-Fi/BT/GPS/FM MT6627 на mainline; [`modem/`](modem) — CCCI модема;
- [`android9/`](android9) — дерево устройства и правки AOSP; [`fox/`](fox) — дерево OrangeFox; [`initramfs/`](initramfs);
- [`nura/aports/`](nura/aports) — пакеты APK; [`scripts/`](scripts) — сборка, прошивка, развёртывание, автотесты UI.

### Что не входит
Образы eMMC, прошивки Wi-Fi/FM/GPS/тача/модема и стоковые демоны, NVRAM (MAC, IMEI), дизассемблер загрузчика,
логотипы. Это файлы производителя: берите их из бэкапа своего планшета (см. docs и
[`touch-fw/README.txt`](touch-fw/README.txt)). Без них не заведутся Wi-Fi, тач, GPS и модем.

---

## English

The **Jlinksz ZH960** tablet (**MediaTek MT6582**, 4×Cortex-A7, Mali-400 MP2, 1 GB RAM, 16 GB eMMC, 800×1280) running
**mainline Linux 7.4-rc5**. Two systems share one kernel:

- **Nura** (postmarketOS/Alpine) — the main one: a **Phosh** tablet or a "server + panel" box with Home Assistant;
- **Android 9** (**LineageOS 16.0**) — booted on demand from the same eMMC.

The kernel is mainline plus a small set of patches and our own drivers. Authors: **Dolbaras**, with Claude (Anthropic).
State as of **2026-12-30**, kernel image **#145**.

> ⚠️ Enthusiast project. The scripts repartition the eMMC data area, write to the `recovery` slot and `misc`, and
> remove the stock Android. Do not touch the `boot` partition or write protection. Take a full eMMC backup first
> (`scripts/dump_emmc.sh`) and keep `mtkclient` at hand.

### Status

✅ works and verified · 🟡 implemented, not fully verified · ❌ not available

| Feature | Linux (Nura) | Android 9 | Notes |
|---|:-:|:-:|---|
| Boot, system selection | ✅ | ✅ | Linux by default; `zh960-bootmode` |
| Recovery | ✅ | ✅ | VOL+ — OrangeFox 12.1, VOL− — rescue menu |
| Display, backlight, GPU | ✅ | ✅ | `mt6582-ovl-drm` KMS driver, `lima`; `drm_hwcomposer` + `minigbm` on Android. GTK4 renders in software (Mali-400 is GLES 2.0 only) |
| 4×Cortex-A7 up to 1.3 GHz | ✅ | ✅ | SoC temperature sensor and throttling |
| GSL1680 touch, rotation | 🟡 | 🟡 | one calibration for both systems |
| Wi-Fi / Bluetooth | ✅ / 🟡 | ✅ / 🟡 | MT6627; Bluetooth pairing and audio untested |
| Speaker, microphone | ✅ | ✅ | headphone detection works, headphone audio not verified by ear |
| GC2355 + GC030A cameras | 🟡 | 🟡 | own V4L2 driver and software ISP, Camera2 on Android; ~19 / ~27 fps; untested in good light, no autofocus |
| GPS | 🟡 | 🟡 | chip and engine work, outdoor fix untested; needs the stock engine files |
| FM radio | 🟡 | 🟡 | finds stations, audio untested |
| Suspend (s2idle) | ✅ | ✅ | wake by power key and RTC alarm; drain not measured |
| Battery, charging | ✅ | ✅ | charge limit for 24/7 use |
| Modem | 🟡 | 🟡 | **2G only**: boots and sees the network; not tested with a SIM; no mobile data, no call audio |
| USB host (OTG), SD, exFAT | 🟡 | 🟡 | configured, untested with real media |
| Home Assistant | ✅ | — | Core + Mosquitto on the tablet, native `zh960-panel` and the web UI |
| 3G | ❌ | ❌ | the 3G modem firmware fails its chip variant check |
| Hardware video | ❌ | ❌ | the codec is driven by a closed library; software decoding only |

Details are in [`docs/STATUS.md`](docs/STATUS.md) (documentation is in Russian).

### Modem
The CCCI driver (`modem/`, a port of MediaTek's GPL code) is a loadable module. The `zh960-modem` service boots the
**stock 2G firmware**, picks the SIM slot that has a card (the second slot is untested with a card) and exposes
`/dev/wwan0at0`: ModemManager uses it on Linux, `rild` with AOSP `reference-ril` on Android (two AOSP bugs are patched
by `scripts/a9_link.sh`). Modem firmware, `ccci_fsd` and NVRAM come from your own stock system.

### Building
See the commands in the Russian section above. Everything is built under `~/build/zh960/` (a path without spaces); the
kernel tree, AOSP sources and the cross-compiler are yours to provide. Put your own SSH public key into
`rootfs-overlay/root/.ssh/authorized_keys`. eMMC layout: [`docs/LAYOUT.md`](docs/LAYOUT.md).

### Not included
eMMC images, Wi-Fi/FM/GPS/touch/modem firmware and stock daemons, NVRAM (MAC, IMEI), the bootloader disassembly, logo
images. These are vendor files: take them from a backup of your own tablet. Wi-Fi, touch, GPS and the modem will not
work without them.
