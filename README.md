# Jlinksz ZH960 (MediaTek MT6582) — mainline Linux 7.4 + Nura (postmarketOS/Alpine)

**[Русский](#русский) · [English](#english)**

---

## Русский

Планшет **Jlinksz ZH960** (SoC **MT6582**, 4×Cortex-A7, Mali-400 MP2, 1 ГБ ОЗУ, eMMC 16 ГБ, экран 800×1280)
на **mainline Linux 7.4-rc5** с дистрибутивом **Nura** (postmarketOS/Alpine, оболочка **Phosh**): аппаратный
рендеринг (`lima` + Mesa), звук, Wi-Fi/Bluetooth, зарядка, акселерометр. Ядро — mainline с небольшим числом патчей
и собственными драйверами; Android с планшета удалён, при включении сразу грузится Linux (~19 с до SSH).

Авторы: **Dolbaras**, при участии Claude (Anthropic). Состояние на **17.12.2026**, образ ядра **#91**.

> ⚠️ Проект для энтузиастов. Скрипты пишут в раздел `recovery`, `expdb` и `/data` планшета и меняют `misc`
> (удаление Android). Раздел `boot` и защиту от записи не трогайте. Перед экспериментами сделайте полный бэкап eMMC
> (`scripts/dump_emmc.sh`).

### Что работает

| | |
|---|---|
| Загрузка | LK грузит образ из слота recovery (команда `boot-recovery` в `misc`); обновление с работающего Linux — `scripts/flash_from_linux.sh`; самовосстановление: паника → перезагрузка, журнал в pstore |
| CPU / память | 4 ядра (SMP), 930 МБ ОЗУ, ZRAM (zstd), частоты 598 / 747 / 1040 МГц (`zh960-cpufreq`, ondemand), arch timer |
| Экран | собственный KMS-драйвер `mt6582-ovl-drm` (OVL → COLOR → BLS → RDMA → DSI → ICN6201), подсветка BLS, снимок экрана через debugfs |
| GPU | Mali-400 через mainline `lima`, домен питания `mt6582-mfg-pd`, Phosh/phoc на GLES2 |
| Тач | Silead GSL1680 (опрос 8 мс), калибровка матрицей libinput по сырым отсчётам (83 точки), растяжка края в драйвере (`silead_edge_fix`), утилита калибровки (`zh960-touch-calib`) |
| Кнопки | питание и VOL+ (PMIC), VOL− (матрица клавиатуры) |
| Питание | зарядка MT6323 (шунт 200 мОм), **ограничение заряда для работы 24/7** (`charge_control_end_threshold`, `charge_behaviour`), выключение при разряде через UPower |
| Wi-Fi / Bluetooth | connsys MT6627 (`connsys/`), постоянный MAC из NVRAM, NetworkManager, BLE-сканирование |
| Звук | ALSA-карта `mt6582-afe`: динамик, встроенный микрофон, дуплекс; UCM2 для PulseAudio; определение наушников по ACCDET (`Headphone Jack`, динамик глушится — звук в наушниках ещё не проверен на слух) |
| Датчики | акселерометр da217 → автоповорот (`iio-sensor-proxy`) |
| Время | RTC MT6323 (год от 1968, как у прошивок MTK) |
| Home Assistant | Core + Mosquitto на планшете; нативная панель `zh960-panel` (GTK3 без WebKit, ~43 МБ, вход как в приложении HA) и веб-панель `zh960-ha` (WebKit2GTK); BLE-датчики через интеграцию `bluetooth` |

USB-host (OTG): роль и VBUS переключаются драйвером `zh960-otg` (проверено без устройства и кабеля).
**Частично:** GPS — стоковый движок запускается и качает прошивку DSP, но чип в Linux молчит (в Android отвечает; ищем разницу в последовательности включения WMT); FM — чип поднят, звукового тракта нет.
**Не работает / не начато:** камеры (GC2355/GC030A: нет ISP/M4U в mainline), 3G (модем встроен в SoC, нет порта CCCI), SD-карта (нет узла `mmc1`), аппаратное декодирование видео
(VDEC в mainline нет, и стоковый Android тоже декодирует программно; программное: 720p H.264 в реальном времени, 1080p нет). Подробнее — [`docs/STATUS.md`](docs/STATUS.md).

### Два режима интерфейса
- **F (планшет)** — Phosh с экраном блокировки.
- **S (сервер + панель)** — только `phoc`, экранная клавиатура и нативная панель Home Assistant на весь экран (веб-интерфейс HA — кнопка «Веб HA»); экран гаснет по
  таймеру, первое касание только будит. Переключение: `zh960-mode server|tablet|status`
  (пакет [`zh960-ui-kiosk`](nura/aports/zh960-ui-kiosk)).

### Быстрый старт
```bash
git clone https://github.com/dolbaras/zh960-mainline-linux && cd zh960-mainline-linux
# доступ к планшету (Nura запущена): ssh по ключу
scripts/sh6.sh 'uname -a'
# собрать образ ядра, развернуть модули и записать образ (порядок важен: модули должны совпадать с образом)
scripts/build_test_boot.sh && scripts/nura_deploy_modules.sh && scripts/flash_from_linux.sh
# пакеты Nura — нативно на планшете (chroot на ПК с Ubuntu ломает AppArmor userns)
scripts/nura_build_pkgs_on_tablet.sh --install device-jlinksz-zh960 linux-nura-mediatek-mt6582
```
Сборка ядра идёт в `~/build/zh960/` (путь без пробелов; дерево mainline 7.4-rc5 и кросс-компилятор
`arm-linux-gnueabihf-` — на вашей стороне). Схема загрузки и удаления Android — `scripts/zh960_drop_android.sh`.

### Что в репозитории
- [`docs/`](docs) — **[STATUS](docs/STATUS.md)** (что работает, ловушки), **[PLAN](docs/PLAN.md)**, **[HARDWARE](docs/HARDWARE.md)** (регистры, IRQ, таблицы), **[HISTORY](docs/HISTORY.md)** (журнал; документация на русском).
- [`kernel/`](kernel) — DTS, патчи mainline (`patches/`) и собственные драйверы (`files/`): `mt6582-ovl-drm`, `mt6582-bls-backlight`, `mt6582-afe`, `mt6323-charger`, `mt6582-mfg-pd`, clk/pd.
- [`connsys/`](connsys) — драйверы Wi-Fi/BT MT6572/82 под mainline (форк downstream `conn_soc`), см. [README](connsys/README.md).
- [`nura/aports/`](nura/aports) — пакеты APK: `device-jlinksz-zh960`, `linux-nura-mediatek-mt6582`, `zh960-connsys`, `zh960-ha-panel`, `zh960-ui-kiosk`.
- [`scripts/`](scripts) — сборка, прошивка, развёртывание, автотесты UI (`zh960_inject.py` через uinput).
- `initramfs/`, `hubmode/`, `rootfs-overlay/`, `tools/` — загрузка, старый режим, эксперименты; [`research/`](research) — собственные замеры, калибровка тача (данные, снятые со стокового Android, не публикуются).

### Что не входит
Образы eMMC и бэкапы, прошивки Wi-Fi/FM (`connsys-fw/`), прошивки тача (`touch-fw/*.fw`), дизассемблер стокового
загрузчика, картинки логотипов, NVRAM с MAC-адресами. Для сборки нужны ваши копии с вашего планшета
(прошивки тача и NVRAM берутся из стока; см. [`touch-fw/README.txt`](touch-fw/README.txt) и docs). Без них
Wi-Fi и тач не заведутся.

---

## English

The **Jlinksz ZH960** tablet (**MediaTek MT6582**, 4×Cortex-A7, Mali-400 MP2, 1 GB RAM, 16 GB eMMC, 800×1280
display) running **mainline Linux 7.4-rc5** with **Nura** (postmarketOS/Alpine, **Phosh** shell): hardware-accelerated
rendering (`lima` + Mesa), audio, Wi-Fi/Bluetooth, charging, accelerometer. The kernel is mainline plus a small set of
patches and our own drivers. Android has been removed from the tablet; it boots straight into Linux (~19 s to SSH).

Authors: **Dolbaras**, with Claude (Anthropic). State as of **2026-12-17**, kernel image **#91**.

> ⚠️ Enthusiast project. The scripts write to the tablet's `recovery` partition, `expdb` and `/data` and change
> `misc` (Android removal). Do not touch the `boot` partition or write protection. Take a full eMMC backup first
> (`scripts/dump_emmc.sh`).

### What works

| | |
|---|---|
| Boot | LK loads the image from the recovery slot (`boot-recovery` command in `misc`); update from a running Linux with `scripts/flash_from_linux.sh`; self-recovery: panic → reboot, crash log in pstore |
| CPU / memory | 4 cores (SMP), 930 MB RAM, ZRAM (zstd), 598 / 747 / 1040 MHz (`zh960-cpufreq`, ondemand), arch timer |
| Display | own KMS driver `mt6582-ovl-drm` (OVL → COLOR → BLS → RDMA → DSI → ICN6201), BLS backlight, screenshots through debugfs |
| GPU | Mali-400 with mainline `lima`, power domain `mt6582-mfg-pd`, Phosh/phoc on GLES2 |
| Touch | Silead GSL1680 (8 ms polling), libinput matrix fitted to raw samples (83 points), edge stretch in the driver (`silead_edge_fix`), calibration tool (`zh960-touch-calib`) |
| Buttons | power and VOL+ (PMIC), VOL− (keypad matrix) |
| Power | MT6323 charger (200 mΩ shunt), **charge limit for 24/7 use** (`charge_control_end_threshold`, `charge_behaviour`), power-off on low battery via UPower |
| Wi-Fi / Bluetooth | MT6627 connsys (`connsys/`), persistent MAC from NVRAM, NetworkManager, BLE scanning |
| Audio | ALSA card `mt6582-afe`: speaker, built-in microphone, duplex; UCM2 for PulseAudio; headphone detection through ACCDET (`Headphone Jack`, mutes the speaker — headphone audio not yet verified by ear) |
| Sensors | da217 accelerometer → auto-rotation (`iio-sensor-proxy`) |
| Clock | MT6323 RTC (year base 1968, like MTK firmwares) |
| Home Assistant | Core + Mosquitto on the tablet; native `zh960-panel` (GTK3, no WebKit, ~43 MB, signs in like the HA app) and the web panel `zh960-ha` (WebKit2GTK); BLE sensors via the `bluetooth` integration |

USB host (OTG): role and VBUS are switched by the `zh960-otg` driver (tested without a device or cable).
**Partial:** GPS — the stock engine starts and downloads the DSP firmware, but the chip stays silent under Linux (it answers under Android; we are comparing the WMT power-on sequences); FM — the chip comes up, no audio path yet.
**Not working / not started:** cameras (GC2355/GC030A: no ISP/M4U in mainline), 3G (the modem is inside the SoC, no CCCI port), SD card (no `mmc1` node), hardware video decoding
(no VDEC in mainline, and the stock Android decodes in software too; software decoding handles 720p H.264 in real time, 1080p does not). Details: [`docs/STATUS.md`](docs/STATUS.md) (in Russian).

### Two UI modes
- **F (tablet)** — Phosh with a lock screen.
- **S (server + panel)** — only `phoc`, the on-screen keyboard and a full-screen native Home Assistant panel (the web UI is one button away); the screen blanks
  on a timer and the first touch only wakes it. Switch with `zh960-mode server|tablet|status`
  (package [`zh960-ui-kiosk`](nura/aports/zh960-ui-kiosk)).

### Quick start
```bash
git clone https://github.com/dolbaras/zh960-mainline-linux && cd zh960-mainline-linux
# reach the tablet (Nura running): key-only ssh
scripts/sh6.sh 'uname -a'
# build the kernel image, deploy modules, flash (order matters: modules must match the image)
scripts/build_test_boot.sh && scripts/nura_deploy_modules.sh && scripts/flash_from_linux.sh
# Nura packages: build natively on the tablet (an Ubuntu host chroot breaks on AppArmor userns)
scripts/nura_build_pkgs_on_tablet.sh --install device-jlinksz-zh960 linux-nura-mediatek-mt6582
```
The kernel is built in `~/build/zh960/` (a path without spaces; the mainline 7.4-rc5 tree and the
`arm-linux-gnueabihf-` cross-compiler are yours to provide). The boot scheme and Android removal:
`scripts/zh960_drop_android.sh`.

### Repository layout
- [`docs/`](docs) — **[STATUS](docs/STATUS.md)** (what works, pitfalls), **[PLAN](docs/PLAN.md)**, **[HARDWARE](docs/HARDWARE.md)** (registers, IRQs, tables), **[HISTORY](docs/HISTORY.md)** (log; documentation is in Russian).
- [`kernel/`](kernel) — DTS, mainline patches (`patches/`) and our drivers (`files/`): `mt6582-ovl-drm`, `mt6582-bls-backlight`, `mt6582-afe`, `mt6323-charger`, `mt6582-mfg-pd`, clk/pd.
- [`connsys/`](connsys) — Wi-Fi/BT drivers for MT6572/82 on mainline (a forward-port of the downstream `conn_soc`), see its [README](connsys/README.md).
- [`nura/aports/`](nura/aports) — APK packages: `device-jlinksz-zh960`, `linux-nura-mediatek-mt6582`, `zh960-connsys`, `zh960-ha-panel`, `zh960-ui-kiosk`.
- [`scripts/`](scripts) — build, flash, deploy, UI autotests (`zh960_inject.py` over uinput).
- `initramfs/`, `hubmode/`, `rootfs-overlay/`, `tools/` — boot, the old mode, experiments; [`research/`](research) — our own measurements, touch calibration (data captured from the stock Android is not published).

### Not included
eMMC images and backups, Wi-Fi/FM firmware (`connsys-fw/`), touch firmware (`touch-fw/*.fw`), the stock bootloader
disassembly, logo images, NVRAM with MAC addresses. You need your own copies from your own tablet (touch firmware and
NVRAM come from the stock system; see [`touch-fw/README.txt`](touch-fw/README.txt) and the docs). Without them Wi-Fi
and touch will not work.
