# Хронологический журнал (архив)
Здесь собраны исходные разделы README за 2026-12-03…12-06 (hub-режим, Alpine-киоск, первые шаги Nura, зарядка, логотипы, GPU, Phosh, KMS).
**Актуальное состояние — в `STATUS.md`, планы — в `PLAN.md`, регистры/пины — в `HARDWARE.md`.** Часть утверждений ниже устарела
(например «nr_cpus=1», «simpledrm», «Тач: phoc не вращает», «пароли» — см. STATUS).

## Структура
- `backup/` — полный бэкап eMMC и сведения об устройстве (см. ниже). **Не удалять.**
- `research/` — скачанные патчи и заметки.
- `kernel/` — патчи, файлы и DTS mainline-ядра; `connsys/` — форк драйверов Wi-Fi/BT MT6582 под ядро 7.4; `connsys-fw/` — прошивки/NVRAM connsys с планшета;
  `touch-fw/` — 42 варианта прошивки тача GSL1680; `rootfs-overlay/` — файлы поверх Alpine; `scripts/` — сборка/прошивка/тесты; `initramfs/`, `hubmode/` — загрузка.
- `build -> ~/build/zh960` — симлинк на сборочное дерево вне «Рабочего стола»
  (пробел в пути ломает kbuild). Внутри: `linux/` — исходники ядра.

## Железо (из adb/dmesg)
- SoC MT6582 (4×Cortex-A7, Mali-400 MP2), настоящая RAM ≈ 1 ГБ (0x80000000–0xbfffffff);
  `MemTotal` 6 ГБ и 6 ядер в Android — подделка ядра.
- eMMC Toshiba 016G92, 16 ГБ, настоящая (14.6 ГиБ). Разделы — `backup/info/dumchar_info.txt`.
- Ядро Android 3.4.67, bootloader — LK (MediaTek), прошивка — LineageOS 14.1 userdebug, root через adb.
- Экран: 800×1280, 32 bpp, stride 3200, DSI → ICN6201 (i2c 2-002d), панель `i107_feixinboe_dsi_vdo`.
  Android-ядро ставит `ro.sf.hwrotation=180`.
- Тач: `mtk-tpd` на i2c 0-0040. Wi-Fi/BT/FM — встроенный connsys (`conn_soc`), только downstream-драйвер.
- Датчики: KXTIK1004, LIS3DH, mir3da, msa (i2c-2). Камеры: FM50AF/CAM_CAL (i2c-1).

## Бэкап
- `backup/info/` — getprop, разделы, dmesg, i2c, packages, build.prop и т.д.
- `backup/parts/mmcblk0boot0.img`, `mmcblk0boot1.img` — boot-разделы eMMC (там preloader).
- `backup/full/mmcblk0.img` — сырой образ всего eMMC (15 723 921 408 байт).
- Снимался при остановленном Android (`stop`) и read-only `/data`.
- Внимание: в Android toolbox `dd` не понимает `bs=1M`, а `adb exec-out` подмешивает stderr в поток —
  всегда `dd ... bs=1048576 2>/dev/null` внутри команды.

## Mainline Linux на ZH960 (ядро 7.4-rc5 + Alpine 3.25 armv7) — ТЕКУЩЕЕ СОСТОЯНИЕ (2026-12-05)
Цель пользователя: довести именно mainline-ядро (не стоковое 3.4) до полной работоспособности: Wi-Fi/BT, графика с Home Assistant, тач и т.д.
Откат в Android обязателен и возможен (бэкап в `backup/`, проверен).

### Что работает на mainline
| Узел | Состояние |
|---|---|
| USB-гаджет (RNDIS, 10.55.0.2), SSH, eMMC, rootfs через loop | да |
| PMIC MT6323 по pwrap (регуляторы, RTC без IRQ, poweroff) | да (патч 0005) |
| Домен питания CONN, затворы клоков PERICFG/INFRACFG_AO | да (`kernel/files/clk-mt6582-gates.c`, `mt6582-conn-pd.c`) |
| Bluetooth (hci0, bluetoothd) | да: модули `connsys/` + `zh960-consys-up.sh` |
| Wi-Fi (wlan0, WPA2, DHCP, интернет) | да: `wlan_gen2.ko`, автозапуск `/etc/zh960-radio.sh`, сеть из `/data/linux/wpa_supplicant.conf` |
| Экран: simpledrm (/dev/dri/card0, 800×1280 r5g6b5 @0xbe300000) | да (без GPU, программный рендер) |
| Тачскрин Silead GSL1680 (i2c0@0x40) | да, события идут (polling 16 мс); калибровка/ориентация не проверена глазами |
| Киоск: sway + Firefox ESR --kiosk на HA :8123, экранная клавиатура squeekboard | запускается из inittab; HA onboarding (создание пользователя) НЕ пройден |
| RTC | устройство есть; после загрузки `hwclock -w`, hctosys отвергает дату 2086 |
| Home Assistant Core, Mosquitto, chrony | да |

### Как собирать и тестировать
- Сборка образа: `INIT_CFLAGS="-DROOTFS_BOOT -DNO_REPORT" scripts/build_test_boot.sh` (применяет патчи 0005/0006, копирует `kernel/files/*`, правит .config, вшивает прошивку тача).
  Модули connsys: `scripts/build_connsys.sh` (сборка в `~/build/zh960/connsys-build`, т.к. пробел в пути ломает kbuild).
- Прошивка в recovery-слот и команды по ssh: `scripts/run_ssh_test.sh 'cmd' ...` (использует `scripts/sh6.sh` — ssh по IPv6 link-local на usb0).
  Планшет должен быть в Android (скрипт сам перезагружает Linux в Android). Запуск Linux: `adb reboot recovery`.
- Файлы rootfs на планшет: `tar cf - ... | scripts/sh6.sh 'cd / && tar xf - && chmod 755 / && chmod 700 /root'` (tar с «./» ломает права `/` и `/root` -> sshd не пустит).
- Писать на eMMC можно ТОЛЬКО в recovery-слот (0x2d80000), expdb и `/data/linux`. Слот **boot** без явного разрешения пользователя не трогать. WDT не отключать.
  Физ. адрес eMMC в Linux = Android + 0xb80000.
- Ловушки: `pkill -f` через ssh убивает собственную сессию (писать `[x]`-паттерн); adb теряет байты на больших потоках (см. память `zh960-adb-transfer-gotchas`);
  `make` >120 с — только в фоне; `INIT_CFLAGS` обязателен; EXTRA_FIRMWARE_DIR не может содержать пробелов (поэтому `~/build/zh960/fwdir`).

### Что сделано в ядре (kernel/)
- `patches/0005-*`: pwrap для MT6582 (`mediatek,mt6582-pwrap`, регистры mt2701, маскируются биты прерывания 1 и 2 — иначе шторм «unexpected interrupt int=0x2» убивает userland),
  MT6323 mfd/RTC без IRQ, Kconfig/Makefile для clk и pmdomain.
- `patches/0006-silead-polling-mode.patch`: silead.c — polling без IRQ, чтение 44 байт кусками по 22 (лимит контроллера: 2-я часть комбинированной транзакции ≤31 байт),
  игнорирование NACK на команду сброса 0xE0=0x88.
- `files/zh960-board.c`: мини-pinmux из DT (`jlinksz,zh960-pinmux`, регистры режима 0x600+(пин/5)*0x10, 3 бита на пин).
- DTS `mt6582-jlinksz-zh960.dts`: pwrap+MT6323, conn_pd, btif/btif_tx/btif_rx, consys (+reserved 1 МиБ @bb000000), wifi, gpio (gpio-mmio, брэнд brcm,bcm6345-gpio, только пины 0–15),
  i2c0 (`mediatek,mt6589-i2c`, `clock-div = <1>` — родитель затворов даёт 26 МГц; при 16 слишком быстро и NACK) + `touchscreen@40`, vgp1 always-on 2.8 В, pinmux (I2C0 = GPIO84/85, RST тача = GPIO14).
- Аппаратные факты MT6582: GPIO-регистры 16-битные банки (по 16 пинов, шаг 0x10; DIR 0x0, PULLEN 0x100, PULLSEL 0x200, DOUT 0x400, DIN 0x500, MODE 0x600, IES 0x900);
  IRQ из downstream = ID−32 для SPI (Wi-Fi HIF 216→SPI184, BTIF SPI50, btif_tx SPI71, btif_rx SPI72, consys wakeup SPI185, pwrap SPI115).
- Тач: прошивка GSL1680 вариант id48 (`DFL_107a_M`, из hw_info=b4M240 в cmdline Android), все 42 варианта извлечены из стокового ядра в `touch-fw/` (формат {offset,val}),
  выбранная копия вшита как `touch-fw/builtin/silead/gsl1680-zh960.fw`. Если координаты окажутся неверными — подставить другой id*.fw в `builtin/`.

### Киоск (rootfs-overlay)
`usr/local/bin/zh960-kiosk.sh` (seatd, udevd, /dev/shm, `dbus-run-session -- sway`), `etc/sway/zh960-kiosk.conf` (`output * transform 270` => 1280×800, squeekboard, браузер),
`zh960-browser.sh` (ждёт HA, Firefox kiosk, профиль /root/kiosk-profile), `zh960-kiosk-loop.sh` (перезапуск; при падении <30 с показывает `/etc/zh960-status.sh`).
Скриншот: `WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/0 grim /tmp/s.png` (`/dev/fb0` при работающем sway экран не отражает).
Пакеты (apk на планшете): cage, sway, seatd, firefox-esr, libinput, eudev, squeekboard, grim, font-dejavu, mesa-dri-gallium.

### TODO / с чего продолжить
1. **Проверить глазами**: ориентацию (`transform 270` в `zh960-kiosk.conf`; если перевёрнуто — 90), соответствие касаний (если зеркально — другой id*.fw или transform), работу squeekboard.
2. **HA onboarding**: создать пользователя (пользователь делает сам; опционально `auth_providers: trusted_networks 127.0.0.1` для автологина киоска).
3. **Производительность**: 1 ядро (nr_cpus=1; ядра 1–3 можно пробовать включить — SMP MT6589/82 в mainline), ОЗУ 930 МБ без swap — Firefox падает по памяти («Managed to allocate after flush»):
   включить ZRAM/swap-файл, облегчить профиль, при необходимости заменить Firefox (epiphany/WPE; chromium для armv7 в Alpine нет).
4. **Подсветка**: управление BLS/PWM (`lcd-backlight`) не сделано — яркость как оставил LK.
5. **Не сделано**: датчики на i2c2 (KXTIK1004/LIS3DH/mir3da), батарея/зарядка (MT6323 charger/fuel gauge), uart0 (probe -2), USB-host, камеры, звук, 3G, FM.
6. Были неожиданные перезагрузки планшета во время apk-установки и запуска kiosk (uptime сбрасывался) — причина не выяснена (память? WDT?); читать `scripts/read_linux_log.py`.
7. Не забыть: слот boot — только по явной просьбе пользователя (`scripts/install_hub_to_boot.sh` запускает он сам).

## Nura (бывший postmarketOS, nura.eco) на ZH960 — ЗАДАЧА №1, состояние на 2026-12-05
Цель пользователя: полноценный Nura на нашем mainline-ядре, со всей аппаратурой (графика с GPU, подсветка, сенсоры, батарея, звук и т.д.), а не киоск-Alpine.
Название: проект переименован в Nura 27.09.2026; репозитории `mirror.nura.eco/postmarketos/v26.12` (armv7 есть), исходники портов — pmaports (`~/build/zh960/nura/pmaports`, gitlab.nura.eco).

### Схема сборки (без root; pmbootstrap не используется — ему нужны root/loop)
- `scripts/nura_chroot.sh` — ARM-chroot на ПК (`~/build/zh960/nura/rootfs`, userns + qemu-user), в нём abuild.
- Пакеты (исходники в `nura/aports/`): `device-jlinksz-zh960` (deviceinfo, cmdline, udev-правило тача), `linux-nura-mediatek-mt6582` (готовое ядро+модули+dtb из хоста),
  `zh960-connsys` (launcher, VHCI-мост, прошивки CONSYS, служба OpenRC `zh960-connsys`: Wi-Fi/BT).
- Порядок: `scripts/build_test_boot.sh` -> `make modules` в `~/build/zh960/linux` -> `scripts/build_connsys.sh` -> `scripts/nura_pack_kernel.sh` -> `scripts/nura_build_pkgs.sh [пакеты]`.
  Готовые .apk: `~/build/zh960/nura/rootfs/root/.local/share/abuild/nura/armv7/` (подписаны ключом `~/build/zh960/nura/rootfs/root/.config/abuild/serj-6b1439bc.rsa*`, ключ именно с этим именем должен лежать в /etc/apk/keys).
- Грабли: busybox tar под qemu-user не умеет chmod (распаковывать на хосте); maintainer в APKBUILD — с email; `pkill/pgrep -f` через ssh убивает собственную сессию (писать `[x]`-паттерн или слать скрипт через stdin);
  apk в userns на ПК не может chown => rootfs ставим НАТИВНО на планшете (`apk --root /data/linux/nura --initdb add ...`).
- **Сеть планшета не достаёт до mirror.nura.eco** (запросы висят; Alpine CDN работает). Поэтому пакеты качаются на ПК (`apk fetch -R` в chroot -> `~/build/zh960/nura/rootfs/mirror/armv7`), индексируются и ставятся на планшете из локального репозитория (передача по USB).
- Включение Nura: на планшете флаг `/data/linux/nura_mode` и rootfs в `/data/linux/nura` (`initramfs/boot.sh` выбирает корень; без флага грузится Alpine из `/data/linux/rootfs` с киоском). Образ ядра: `scripts/build_test_boot.sh` + `scripts/run_ssh_test.sh`.

### Решение по графике (важно, пользователь требует настоящую графику, а не программный рендер)
1. **GPU Mali-400 MP2**: драйвер `lima` есть в ядре (собран модулем), Mesa lima есть. Нужно: узел GPU в DTS (адреса ~0x13000000, 5 IRQ), питание домена MFG через SPM (по образцу `mt6582-conn-pd.c`), клоки/PLL MFG из `mt_clkmgr.c` стокового ядра.
2. **Дисплейный конвейер** (сейчас только simpledrm поверх буфера LK @0xbe300000): порт `mediatek-drm` под DISP MT6582 (OVL, RDMA, COLOR, BLS, DSI+MIPI-PHY) + бридж ICN6201 (i2c 2-002d, панель `i107_feixinboe_dsi_vdo`). Ближайший родственник — MT2701. Самая трудоёмкая часть, нужен реверс регистров стокового ядра.
3. **Подсветка**: BLS/PWM (`lcd-backlight`).
4. Дальше: датчики i2c2 (LIS3DH, KXTIK1004 ~ KXTJ9, mir3da, msa), батарея/зарядка MT6323, звук (AFE+кодек), камеры, 3G (CCCI), USB-host, FM/GPS (модули connsys уже собираются).
5. Оболочка: сейчас ставится `postmarketos-ui-sway` (лёгкая); Phosh/Plasma Mobile имеет смысл только после GPU.
- Модули `lima` на планшете пока не грузятся («invalid module format») — в Alpine-rootfs лежат модули от старой сборки ядра; в Nura они придут из нашего пакета ядра.

### СОСТОЯНИЕ NURA (2026-12-05, вечер): ЗАГРУЖАЕТСЯ И РАБОТАЕТ
- Загрузка: флаг `/data/linux/nura_mode` (есть) + образ в recovery-слоте (`scripts/build_test_boot.sh`, прошить `scripts/flash_chunked.py ... 0x2d80000 --yes`, `adb reboot recovery`). Без флага — Alpine+киоск HA. Убрать флаг: из Android `adb shell rm /data/linux/nura_mode`.
- Доступ: `ssh root@10.55.0.2` / `user@10.55.0.2` (ключ `~/build/zh960/ssh/id_ed25519`, пароль root — задан локально, пароль user — цифровой код (см. ниже) — СМЕНИТЬ root при необходимости), USB 10.55.0.2 + DHCP для ПК (unudhcpd), Wi-Fi через NetworkManager (сети из Android в `/etc/NetworkManager/system-connections`), BT hci0.
- Работает: OpenRC, udev, dbus, sshd, NetworkManager+Wi-Fi (wlan0 получает адрес), Bluetooth, zh960-connsys, nftables (после добавления NF_TABLES_INET в ядро), tinydm autologin `user` -> sway (поворот `transform 270`, программный рендер pixman), тач.
- Исправления, сделанные ВРУЧНУЮ в rootfs (apk --root не отработал их скрипты) — при переустановке повторить:
  1. системные пользователи/группы: pre-install скрипты в chroot (`chroot /data/linux/nura /bin/busybox sh`, PATH обязателен), затем вручную sshd/klogd/pulse/pipewire/netdev (см. историю), `user` (uid 10000) в wheel/video/input/audio/render/netdev/plugdev;
  2. usr-merge не выполнен: `ln -s ../usr/lib/modules /lib/modules`, прошивки копируются в `/lib/firmware`; `depmod`-индекс из пакета ядра годится;
  3. `/etc/local.d/10-zh960-usb.start` (usb0 10.55.0.2) и `20-zh960-sway.start` (нет обоев pmOS -> swaynag «errors in config»; в `nura/overlay/`), `/etc/conf.d/unudhcpd.usb0`, NM: usb0 unmanaged, permanent MAC;
  4. в пакете zh960-connsys был баг двойного `firmware/` (исправлен в APKBUILD, пакет надо пересобрать); `/system/etc/firmware -> /usr/share/zh960/firmware`.
  5. время: после загрузки RTC=2086 -> TLS не работает; `date -s` с ПК (`scripts/sync_time.sh` для Alpine; для Nura `scripts/sh6.sh "date -s @$(date +%s); hwclock -w"`), далее chronyd.
- Не сделано: пересборка пакетов с исправлениями; swap/zram проверен частично (zram stopped); экранная клавиатура; Home Assistant в Nura (пока HA только в Alpine `/data/linux/rootfs`); пакеты Nura с mirror.nura.eco с планшета недоступны (возможно из-за времени 2086 — перепроверить после `date -s`).
- Следующие шаги: GPU Mali-400 (lima, DTS), подсветка, дисплейный драйвер, датчики/батарея/звук (см. выше), затем Phosh/Plasma Mobile.

## Режим «хаб» (стоковое ядро 3.4.67 + Alpine) — всё железо работает
Второй способ запуска Linux, когда нужны Wi-Fi/BT/тач/батарея/RTC (в mainline их драйверов нет). Ядро и драйверы MTK берутся из
Lineage `bootimg.img`, ramdisk — тот же, но без zygote: вместо Android-фреймворка `init` запускает `/data/linux/zh960-start.sh`
(`hubmode/zh960-start.sh`), который поднимает USB-RNDIS (10.55.0.2, DHCP для ПК), Wi-Fi (`/dev/wmtWifi`, wpa_supplicant nl80211 с сетью из Android)
и в chroot `/data/linux/rootfs` запускает `etc/zh960-supervisor.sh` (dropbear, mosquitto, chrony, Home Assistant).
- Сборка образа: `scripts/build_hub_boot.sh` -> `~/build/zh960/out/hub_boot.img`; прошивка в recovery: `scripts/flash_chunked.py ... 0x2d80000 --yes`.
- Нюансы ядра 3.4: sshd (OpenSSH 10) не работает (нет PR_SET_NO_NEW_PRIVS) -> dropbear; сокеты только группе inet (3003) -> группа добавляется в supervisor;
  Android netd оставляет policy-routing без таблицы main -> `ip rule add lookup main`.
- Доступ: `ssh root@10.55.0.2` (ключ `~/build/zh960/ssh/id_ed25519`) или по адресу Wi-Fi; HA: порт 8123, MQTT: 1883.
- **Что работает в режиме «хаб»**: Wi-Fi (wlan0, сеть из Android), интернет, Home Assistant (:8123, MQTT-интеграция уже добавлена), Mosquitto (:1883),
  chrony (время по NTP), RTC ядра, батарея/температуры/нагрузка/яркость → MQTT с HA discovery (`/usr/local/bin/zh960-sensors.py`),
  BLE-сканер поверх сырого HCI `/dev/stpbt` (`zh960-ble.py`: реклама → `zh960/ble/<MAC>`, термометры ATC/pvvx → сенсоры HA),
  экран статуса через fb0 (`zh960-display.py`, ориентация не проверена глазами), USB-RNDIS + dropbear.
- **Запуск**: `adb reboot recovery` (или Vol↑+Power). Обычное включение — Android. Режим Android вместо хаба из этого же образа: `touch /data/linux/android_mode`.
- **Сделать хаб загрузкой по умолчанию** (слот boot, запускает пользователь): `scripts/install_hub_to_boot.sh`; откат — `scripts/restore_stock_boot.sh`;
  вернуть TWRP в recovery — `scripts/restore_stock_recovery.sh`.
- **Mainline-ядро** (`scripts/build_test_boot.sh`) — основная цель, состояние и TODO см. раздел выше (Wi-Fi/BT/RTC/тач/киоск уже работают, 1 ядро).
- Не сделано: тач (Silead GSL1680 в downstream — работает, UI нет), камеры, звук, 3G-модем, USB-host (cmode=1 в mt_usb, не проверялся).

### Зарядка/батарея MT6323 (2026-12-05, ночь) — собрано, НЕ проверено на железе
- `kernel/files/mt6323-charger.c`: power_supply `battery` + `charger` (CV 4.2 В, ток по умолчанию 450 мА, перезаряд <4.11 В, конец заряда <150 мА, сторожевой таймер chrwdt пингуется каждые 2 с, VBAT/ISENSE/VCDT через AUXADC). Определения типа зарядки (BC1.1) нет.
- Интеграция: `scripts/build_test_boot.sh` (блок 1a4: копирование, Makefile, MFD-ячейка в `mt6323_noirq_devs`, `POWER_SUPPLY=y`), узел `charger` в DTS под `pmic`.
- Образ `~/build/zh960/out/test_boot.img` собран (с GPU mfg-pd + lima + charger), в recovery-слот ещё НЕ записан (планшет заряжается выключенным).
- Проверка после зарядки: `cat /sys/class/power_supply/*/{status,voltage_now,current_now,capacity}`, `dmesg | grep -iE "mfg|lima|mali"`, `ls /dev/dri`.

### Логотипы и анимации зарядки (раздел `logo`, 2026-12-05)
- Где: раздел `logo` (смещение 0x1400000, 64 МБ по dumchar; образ 20 МБ в `backup/parts/logo.img`). Читает их LK (загрузчик), не ядро: логотип загрузки, экран «разряжена», анимация зарядки при выключенном планшете — всё оттуда.
- Формат: заголовок MTK 512 байт (магия 0x58881688, имя "LOGO"), затем `count`(u32) `blob_size`(u32), таблица смещений, затем 117 zlib-блоков (RGB565 «сырые» картинки, порядок байт «BGR;16» в PIL). Несколько наборов под разные разрешения; наш — 1280×800 (панель повёрнута): 0 = MEDIATEK+Android (загрузка), 1 = «разряжена» (синяя рамка батареи), 2 = батарея с молнией, 3 = «Error! Please plug out charger», 25–35 = кадры заряда, 37 = «100%», 38 = «Loading…». Мелкие блоки 4–24 — цифры/«%»/полоски для экрана с процентами (его точное соответствие не установлено).
- Распаковано в `logo/raw/*.bin` и `logo/png/*.png` (1280×800), контактные листы `logo/sheet_*.png`.
- Замена: перепаковать zlib-блоки теми же размерами/форматом, записать раздел `logo`. Пока НЕ делалось: запись в `logo` не входит в разрешённые, нужен явный ОК пользователя; бэкап есть.

### Подготовка, пока планшет заряжался (2026-12-05, ночь)
- Образ `~/build/zh960/out/test_boot.img` (13715456 Б) пересобран: GPU (mfg-pd + lima), зарядка MT6323, акселерометр DA311 (mir3da, i2c2@0x26, узел `i2c2` в DTS; IIO + DA311 + KXCJK1013 + ST accel). НЕ записан в recovery-слот.
- Модули (lima.ko и др.) пересобраны под этот конфиг, пакет ядра Nura `nura/dist/linux-nura-mediatek-mt6582-*.tar.gz` перепакован (на планшет не ставился; после записи образа нужно обновить модули в /data/linux/nura, иначе vermagic/CRC lima.ko может не совпасть).
- Mesa 26.3.1 в локальном мироре содержит `lima_dri.so`, `mediatek_dri.so`, `kms_swrast_dri.so` — аппаратный GLES возможен. Пока дисплей = simpledrm, wlroots рисует на render-ноде lima и копирует в dumb-буфер (не zero-copy); полный путь — драйвер дисплея.
- ВНИМАНИЕ: `make modules` в `~/build/zh960/linux` ТОЛЬКО с `export ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf-`; без этого .config портится (x86 syncconfig). Восстановление: `cp nura/dist/config-nura-mediatek-mt6582.armv7 linux/.config` + `scripts/build_test_boot.sh`.
- Не определено: номера GPIO и режимы I2C1/I2C2 (в mainline таблицы пинов MT6582 нет); пока полагаемся на то, что LK включил i2c2.

### Подсветка и карта регистров дисплея (2026-12-05, ночь)
- `kernel/files/mt6582-bls-backlight.c` + узел `backlight@1400a000` в DTS: класс backlight `lcd-backlight` (0–255 → ШИМ-скважность BLS_PWM_DUTY 0..1023, бит PWM_EN = BLS_EN[16]). Тактирование и режим BLS ожидаются от LK. Не проверено на железе: после загрузки смотреть `dmesg | grep BLS` и `/sys/class/backlight/lcd-backlight/`.
- Физические адреса DISP (из downstream ddp_reg.h, виртуальный f4000000 → физ. 14000000): MMSYS_CONFIG 0x14000000 (CG_CON0 +0x100, SET +0x104, CLR +0x108), OVL 0x14007000, RDMA 0x14008000, WDMA 0x14009000, BLS 0x1400A000, COLOR 0x1400B000, DSI 0x1400C000, DPI 0x1400D000, MM_MUTEX 0x1400E000, MM_CMDQ 0x1400F000, SMI_LARB0 0x14010000, SMI_COMMON 0x14011000.
- Пакеты Nura пересобраны (device-jlinksz-zh960 r1 с local.d-скриптом sway, zh960-connsys r1 с исправленным путём прошивок, linux-nura r+1 с новыми модулями) — в `~/build/zh960/nura/rootfs/root/packages/nura/armv7`; на планшет ещё не ставились.

### GPU Mali-400 РАБОТАЕТ (2026-12-05, ночь)
- Причины провала: (1) имя устройства mfg-pd совпало с conn-pd (оба начинались с reg 0x10006000) — теперь первым в `reg` идёт 0x13000000; (2) lima не находил провайдер клока: `dummy_bus` (clock-output-names "dummy26m") не регистрируется как провайдер из-за дубля имени — завёл отдельный `gpu_clk` (fixed-clock "mfg-fixed").
- Итог: `lima: gp/pp0/pp1 mali400 1.1, L2 64K`, `/dev/dri/renderD128` + card1; sway работает с `WLR_RENDERER=gles2`, `WLR_RENDER_DRM_DEVICE=/dev/dri/renderD128` (в /etc/profile.d/zh960-graphics.sh на планшете; бэкап пиксмана в /root/zh960-graphics.sh.pixman); счётчики IRQ gp/pp0/pp1 растут — рендер идёт на GPU. Вывод на экран — через simpledrm (копирование), пока нет драйвера DISP.
- Акселерометр: чип 0x26 = NSA/DA213-семейство, mainline `da217` (iio:device0, ось Z ≈ −3949 при плоском положении экраном вверх).
- Зарядка: драйвер работает (Charging, Vbat/Vchr читаются); оценка процента по напряжению грубая (Android показывал 49% при 61% у нас) — откалибровать.
- Цикл обновления образа с работающего Linux: `scripts/flash_from_linux.sh` (reboot из Linux в Nura надо `reboot -f`, обычный `reboot` под openrc-init не срабатывает).

### Аппаратное декодирование видео (VDEC) — разведка
- В mainline для MT6582 драйвера нет (mtk-vcodec поддерживает MT8173/MT8183 и др.). Mali-400 видео не декодирует.
- Исходники регистрового уровня есть в референсе ubports/kernel_vegetahd: `mediatek/platform/mt6582/kernel/drivers/ldvt/vdec/hal/vdec_hw_*.c|h`, `vdec_hal_if_*` (H.264, MPEG-1/2/4, VP8, VP6, WMV, RM, AVS) — основа для V4L2-драйвера. Для него нужен также M4U/SMI (IOMMU/larb) MT6582, иначе буферы VDEC нельзя адресовать — это отдельный большой этап (порядок недель работы, нужен отладочный доступ к железу).

### Phosh установлен и запущен (2026-12-06)
- Пакеты Phosh (postmarketos-ui-phosh 34, phosh/phoc 0.59, epiphany, gnome-console, калькулятор, текстовый редактор, nautilus, iio-sensor-proxy, foot, wvkbd, fuzzel; ~460 пакетов, 970 МБ) скачаны на ПК в `~/build/zh960/nura/rootfs/mirror2` и поставлены `scripts/nura_add_packages.sh` в работающую Nura (apk --no-network из /root/nura-mirror2). Ошибки apk (4) — скрипты/триггеры (в т.ч. mkinitfs), на работу не влияют.
- Сессия: `tinydm-set-session -f -s /usr/share/wayland-sessions/phosh.desktop` (вернуть sway: `.../sway.desktop`). Конфиг phoc: `/etc/phosh/phoc.ini` (`[output:DSI-1] rotate=270 scale=1`; раньше разъём назывался Unknown-1). Среда: /etc/profile.d/zh960-graphics.sh (gles2 + renderD128 + NO_HARDWARE_CURSORS).
- Проверено: phoc на lima — счётчики IRQ gp/pp0/pp1 растут тысячами; память ~214 МБ из 930 после старта.

### KMS-драйвер вывода (2026-12-06) — РАБОТАЕТ, картинка Phosh подтверждена глазами (после правки MUTEX)
- `kernel/files/mt6582-ovl-drm.c` + узел `display@14007000` в DTS (simple-framebuffer отключён): DRM-устройство `mediatek` (имя нужно Mesa kmsro → mediatek_dri.so) со слоем 2 OVL (L2_CON/SRC_SIZE/ADDR/PITCH, SRC_CON бит L3 выключен), CMA-dumb-буферы, форматы XRGB8888 (CLRFMT=4) и RGB565 (CLRFMT=1), vblank по hrtimer 62 Гц, DPMS через подсветку (backlight_enable/disable). Конвейер OVL→…→DSI и панель остаются от LK и не трогаются.
- Итог: phoc/Phosh на KMS card0 + lima (GL renderer Mali400, zero-copy, без WLR_RENDER_DRM_DEVICE), счётчики gp/pp0 растут, сканируется буфер 0xB77xxxxx, L2_CON=0x40FF, pitch 0xC80. DPMS проверен: mode 3 → crtc disabled + PWM_EN=0, mode 0 → enabled.
- Имя разъёма теперь DSI-1 (раньше Unknown-1) → `/etc/phosh/phoc.ini [output:DSI-1] rotate=270 scale=1` (копия в `nura/overlay/etc/phosh`, `etc/profile.d/zh960-graphics.sh`).
- Откат на simpledrm: убрать `status = "disabled"` в `framebuffer0` и `display@14007000` из DTS (или записать `images/test_boot.simpledrm-lima-pwrkey.img` — последний образ с simpledrm).
- Проверено: картинка Phosh, поворот, цвета обоев (зелёные — R/B не перепутаны, по дампу буфера и глазами пользователя). Кадровый темп и плавность не измерялись.
- Кнопка питания: PMIC-опрос (`mt6323-pwrkey`, CHRSTATUS 0x142 бит1=PWRKEY, бит2=HOMEKEY), elogind видит нажатия.
- Исправлено: группа `/usr/libexec/dbus-daemon-launch-helper` → messagebus (иначе не стартовали UPower/UDisks2 и падал gsd-power).
- Акселерометр da217 (i2c2@0x26): Z ≈ −3950 при положении экраном вверх (знак инвертирован); mount-matrix X/Y подобрать по данным в 5 положениях (нужен человек). iio-sensor-proxy автоматически НЕ запускается (rc-service вручную), поэтому автоповорот выключен.

- **ВАЖНО (найдено 2026-12-06): регистры OVL теневые.** Записи в L2_*/SRC_CON применяются только если они сделаны под захваченным MM_MUTEX0 (0x1400E000): `MUTEX0_EN(+0x20)=1; MUTEX0(+0x24)=1; ждать бит1; писать OVL; MUTEX0=0` (как downstream disp_path_get/release_mutex). Без этого чтения регистров показывают новые значения, но экран продолжает показывать логотип LK (MEDIATEK+Android). В DTS у `display@14007000` второй reg `<0x1400e000 0x100>`. Образ: `images/test_boot.ovl-kms-mutex.img`.
- Отладка: `/sys/kernel/debug/dri/0/scanout` — сырой дамп буфера, который сканирует плоскость (XRGB8888 800x1280, PIL 'BGRA'); не требует /dev/mem (он не читает highmem >0xb0000000).
- **Ориентация «прыгала» после блокировки — причина найдена (исходники phosh 0.59, `src/rotation-manager.c: fixup_lockscreen_orientation`):** Phosh на «телефоне» (chassis handset/unknown) при блокировке принудительно ставит портрет, при разблокировке возвращает прежнюю. Chassis он берёт из `org.freedesktop.hostname1` (systemd-hostnamed) на системной шине, которого на openrc нет → тип UNKNOWN = телефон. Решение: заглушка `zh960-hostnamed` (python+Gio, `/usr/libexec`, DBus-активация `/usr/share/dbus-1/system-services/org.freedesktop.hostname1.service`, политика в `system.d`), отдаёт `CHASSIS="tablet"` из `/etc/machine-info`; в пакете `device-jlinksz-zh960` (pkgrel 3). Проверено дампом `scanout`: альбом до и после Lock+DPMS.
- **Тач (2026-12-06, исправлено и подтверждено):** phoc/wlroots ВРАЩАЮТ координаты тача вместе с transform вывода и считают, что система координат тача = родная система панели (портрет 800×1280). Тач физически повёрнут (сырые X вправо, Y вниз в альбомном виде; углы TL 22,31 / TR 1493,24 / BL 9,859 / BR 1548,865), поэтому в DTS у `touchscreen@40`: `touchscreen-size-x=1600`, `size-y=900`, `touchscreen-inverted-x`, `touchscreen-swapped-x-y` (u=rawY, v=1600−rawX) — после этого тач верен в любой ориентации, автоповорот не потребует матриц тача. `LIBINPUT_CALIBRATION_MATRIX` в `90-zh960-touch.rules` — единичная. Образ `images/test_boot.ovl-kms-touchrot.img`.
- Ловушка: `rc-service tinydm restart` НЕ убивает старую сессию → два `phoc` дерутся за DRM master (ориентация прыгает). Перезапускать так: `rc-service tinydm stop; pkill -KILL -u user; rc-service tinydm start`.
- Экран блокировки Phosh: нужен PAM-сервис `/etc/pam.d/phosh` (в Alpine нет; пакет device-jlinksz-zh960 ≥ r4) и `/etc/shadow` 0640 root:shadow (unix_chkpwd — setgid shadow); иначе `pam_authenticate error ... cannot retrieve authentication info` и любой код отклоняется. Пароль `user` — цифровой (клавиатура блокировки только цифровая), сообщён пользователю в чате; root/SSH — `zh960`.

## Инцидент 2026-12-07: Linux не грузился (oops в модулях)
Симптомы: `adb reboot recovery` → Linux живёт 35–45 с и сам возвращается в Android; либо консоль с повтором `udevd: slow … libinput-fuzz-extract … timeout: killing`; либо RCU stall (CPU 3 не отвечает на NMI). Версии «SMP», «libinput», «файловая система», «питание» отброшены: `nr_cpus=1` не помогал, ФС `clean`. Фото экрана с отладочным ядром (`SOFTLOCKUP/HUNG_TASK`) показало oops в `mtk_wmt_probe` (модуль `mtk_stp_wmt_soc`), затем после его временного удаления — в `bt_sock_alloc` (штатный `bluetooth.ko`): NULL-разыменование = модули собраны под другую раскладку структур, чем загруженное ядро. Причина: ночью (2026-12-06 23:26) упакован пакет ядра с модулями из дерева, не совпадавшего с образом в recovery-слоте; первая перезагрузка после этого дала сбой. Лечение: `make modules` + `build_connsys.sh` + `nura_pack_kernel.sh` из текущего дерева, разворот в rootfs с проверкой MD5 (`scripts/nura_deploy_modules.sh`), образ `images/test_boot.smp-lockdbg.img` (4 ядра, отладочные детекторы). Побочно найдено и исправлено: часы (zh960-time), не стартовавшие службы default (90-zh960-services.start), greetd. Старое дерево модулей — на планшете в `/root/modules-old/`. TODO: пересобрать apk-пакеты (kernel pkgrel+1, device pkgrel 8 с `zh960-time`, `90-zh960-services.start`, `rc_logger`), чтобы `apk` не вернул старые модули.
Замер кнопок громкости (тот же день) — см. `research/android-dump/README.md`: VOL− = GPIO 74/75, VOL+ = GPIO 90.

## 2026-12-07: графика и скорость интерфейса
- Жалоба: Home Assistant в Epiphany открывается «безумно медленно». Проверено: Epiphany не стартовал из-за отсутствия `CONFIG_USER_NS` (bubblewrap) → включено в `build_test_boot.sh` (образ `images/test_boot.userns.img`).
- Бенчмарки на планшете (частота, латентность кэшей/DRAM, пропускная способность) идентичны стоковому Android → узкое место — железо (Cortex-A7 1,04 ГГц, 1 ГБ), а не конфигурация Linux.
- GTK4 GL-рендер недоступен (Mali-400 = GLES 2.0): `GDK_DEBUG=opengl` показывает отказ на GLES 3.0 / GL 3.3. Применены программный рендер и облегчённые настройки Epiphany (см. STATUS, ловушка 13). Окончательную оценку скорости даёт только человек у экрана: при погашенном/заблокированном экране WebKit не рисует и замер некорректен.
- Keypad-узел в DTS переведён в `status = "disabled"` (мусорные события), собственный драйвер KP — в плане.
- Пакеты пересобраны и поставлены: `device-jlinksz-zh960-1-r8` (init.d `zh960-time`/`zh960-blackbox`, `local.d/90-zh960-services.start`, `profile.d/zh960-graphics.sh`, без старых `05-zh960-time.*`), `linux-nura-mediatek-mt6582-7.4_rc5-r2` (модули побайтно равны установленным). Резервная копия rootfs: `backup/nura-rootfs-20261207.tar.gz` (первая версия, позже пересоздана без /data; восстановление — распаковать в каталог `/data/linux/nura` из Android).

## 2026-12-07 (вечер): стабильность и звук
- **Корень «службы default не стартуют сами» найден и устранён**: часы при загрузке (1970/2086) давали OpenRC метки «из будущего/прошлого» → устаревший кэш зависимостей. С `zh960-time` в boot-уровне все службы стартуют сами; костыль `90-zh960-services.start` удалён. Проверено полным циклом `reboot` → Android → `adb reboot recovery` → Linux.
- Штатный `reboot` из Nura работает (OpenRC shutdown выгружает Wi-Fi/zram, ~50 с до Android); `reboot -f` нужен только в скриптах прошивки.
- `page allocation failure` (GFP_ATOMIC: USB-RNDIS, Wi-Fi rx) при активном вводе-выводе → `vm.min_free_kbytes=16384`, `watermark_scale_factor=30`.
- `openrc-settingsd` падал (два владельца `hostname1`: наша заглушка + он сам; плюс нет `/etc/localtime`) → заглушка удалена, пояс Europe/Kyiv, Chassis берётся из `/etc/machine-info`.
- Сон по простою на батарее (`sleep-inactive-battery-type=suspend`, 15 мин) отключён: suspend не отлажен, планшет — сервер HA.
- Ядро: `SYN_COOKIES`, `mt6779-keypad` включён (9×9, VOL−), `mt6323-pwrkey` HOMEKEY → `KEY_VOLUMEUP`, звук `mt6582-afe` (см. HARDWARE.md «Звук»). Образ `images/test_boot.audio-kp.img`.
- Пакеты: device r9, kernel r3 (модули, включая `mt6582-afe.ko`).
- Резервная копия rootfs без `/data`: `backup/nura-rootfs-20261207.tar.gz` (~0,9 ГБ; первая версия по ошибке захватила Android-`/data` — 7,5 ГБ, удалена).

- Итоговый образ дня `images/test_boot.final-0712.img` (+ свойства батареи 3500 мА·ч для UPower, звук: регуляторы `Analog Output Gain`/`Speaker Amp` — аналоговое усиление у стока фиксировано 3, громкость цифровая), kernel r4. Полная проверка `scripts/nura_healthcheck.sh`: служб в сбое нет, HA 200, ошибок ядра нет. ModemManager убран из default.

## 2026-12-09: «вылизывание» — подсветка, громкость, тач, таймеры, часы, чистка
Жалобы пользователя: ползунок громкости не работает, яркость «живёт своей жизнью», тач неточен у краёв; просьба убрать костыли и мусор, по возможности обойтись GTK3.
- **Подсветка.** Регистры BLS теневые: применяются только при освобождении MM_MUTEX, в MOD которого есть BLS (бит 9). Сток использует MUTEX3 (MOD=0x200, SOF single); наш MUTEX0 (OVL, MOD=0x488) BLS не содержал → PWM_DUTY не применялся, пад GPIO90 (MODE1 = DISP_PWM, а не кнопка!) всегда 100 %. Драйвер `mt6582-bls-backlight.c` переписан (MUTEX3, линейная шкала 0–255, минимум ~2 % ШИМ); замер скважности на паде: 2 → 2 %, 32 → 12 %, 128 → 46 %, 255 → 100 %.
- **Громкость.** Программная громкость PulseAudio работала, но `speaker-test` от root шёл мимо pulse. Добавлен аппаратный регулятор `Master Playback Volume` (DL_SRC2_CON1[31:16], 0xf74f = 0 дБ, TLV −50…0 дБ) → pulse: `HW_VOLUME_CTRL DECIBEL_VOLUME`, ползунок 40 % → значение 53.
- **Тач.** Калибровка по 20 точкам (`research/calib/calib.py`, GTK3 + cairo; сначала падала без `py3-cairo`) → udev `LIBINPUT_CALIBRATION_MATRIX` (масштаб +1,7 %/−1 %, сдвиг ~20 px по длинной стороне).
- **Сбой загрузки «RCU stall CPU3 на 54 с».** Не eMMC: `build_test_boot.sh` без `INIT_CFLAGS` собирал отладочный init (`report_and_hang` через REPORT_AT). Теперь рабочий режим — по умолчанию. eMMC переведена на 50 МГц: 41 МБ/с, MD5 контрольных областей совпали.
- **Arch timer.** Первая попытка (узел `arm,armv7-timer`) вешала ядро без лога. Модуль-зонд показал CNTPCT = 0 на всех ядрах — счётчик стоит. В mainline для MT6589/MT8127 его включает GPT6 (`mach-mediatek/mediatek.c`); `devmem 0x10008060 0x31` → счётчик 13 МГц. Патч 0008 добавляет MT6582 в этот список → `arch_sys_counter`, high-res таймеры, NO_HZ_IDLE; ушли «dummy_timer is not functional» и «Could not switch to high resolution mode».
- **RTC.** Прошивки MTK хранят год − 1968, mainline — год − 1900 с переносом диапазона: после Android Linux видел 2086, после Linux Android увидел бы 2094. Патч 0007 + `mediatek,year-base-1968`: часы верны в обеих системах (проверено циклом Linux → Android → Linux), `zh960-time` удалён (он ещё и откатывал верное время на метку 7 декабря).
- **Чистка.** Сессия Phosh без gsd Color/PrintNotifications/Sharing/Smartcard/UsbProtection/Wwan и без автозапуска udiskie (34 МБ), localsearch, geoclue-demo, evolution-alarm, pkcs11, ssh-agent → свободно 414 МБ вместо 357. Из runlevel убраны polkit (D-Bus-активация; служба падала «failed» из-за гонки за имя), haveged, usb-signaller, zh960-blackbox (sync на каждую строку kmsg). PAM sshd без gnome-keyring (копились демоны). elogind: сон запрещён (пробуждения по кнопке нет). Удалены остатки sway-киоска (по пути `apk del` снёс tinydm/autologin — сразу возвращены и закреплены в world). apk «3 errors» = триггер mkinitfs: нет `regulatory.db` в `/usr/lib/firmware` (поставлен `wireless-regdb` + ссылки) и `deviceinfo_generate_bootimg=true` без android-tools (выключено: образ делает `build_test_boot.sh`); `/etc/apk/repositories` указывал на удалённое зеркало.
- **Логи ядра.** `loglevel=4` вместо `ignore_loglevel loglevel=8` (fbcon с поворотом рисовал каждое сообщение); `clock-frequency` у CPU; connsys: штатные сообщения больше не печатаются как ERR/WARN, пустой `regulator_set_mode(vcn18)` убран.
- **GTK4 → GTK3.** Phosh уже GTK3. GTK4 на Mali-400 рисует программно (нужен GLES 3.0). WebKit2GTK 4.1 (GTK3) с `GDK_GL=gles` композитит на GPU (WebKitWebProcess открывает renderD128): страница HA до FINISHED ~6,5 с против ~8,3 с в GTK4-WebKit → своя панель `zh960-ha` (пакет `zh960-ha-panel`). GTK4-дубликаты заменены: foot, mousepad, galculator (замеры в STATUS, ловушка 13). Док Phosh настроен под планшет.
- **Сборка пакетов** на ПК сломалась: после перезагрузки Ubuntu вернула `kernel.apparmor_restrict_unprivileged_userns=1` (нужен sudo). Добавлен `scripts/nura_build_pkgs_on_tablet.sh` — нативная сборка и подпись на планшете. Пакеты: device r17, kernel r6, zh960-ha-panel r0 (connsys-прошивки без изменений, r0).
- **Home Assistant.** Журнал — самим HA с ежедневной ротацией (`/var/log/homeassistant/`), stderr в /dev/null (дублировал журнал). Штатный stop не находил процесс (HA переименовывает себя в `{hass}`) → stop по pid-файлу. Ошибки старта conversation/assist/camera/infrared были из-за прав: часть пакетов venv поставлена pip с umask 077 → `chmod -R a+rX /opt/ha` (в `nura_postinstall.sh`); доставлены отсутствовавшие требования conversation/assist/camera (numpy без openblas, unicode-rbnf, intents, gazetteer-matcher, turbojpeg, pymicro-vad, pyspeex-noise) и `ffmpeg`. Журнал после старта — без ошибок.
- «Проверка тача» в меню (`zh960-touch-calib`): до калибровки средняя ошибка 24,5 px (макс. 48), ожидаемо после ~14 px (остаток аффинной подгонки, включая неточность пальца).
- Светодиод/вибромотор (план 5.1/5.2): в стоке LED `red` в режиме PMIC с индексом −1 (не подключён), вибромотора нет — закрыто.
- Резервная копия чистого состояния: `backup/nura-rootfs-20261209.tar.gz` (1,6 ГБ).
- Образы: `images/test_boot.archtimer-rtc-0912.img`, итоговый `images/test_boot.quiet-0912.img`.

## 2026-12-09 (день): отказ от Android
- Проверено: fastboot этого LK не пишет и не грузит; LK исполняет `boot-recovery` из `misc` (смещение 0, область BCB пуста; ENV_v1 на +0x20000 не тронут).
- `scripts/zh960_drop_android.sh`: `bcb` записан → Linux грузится сам при включении и `reboot` за ~19 с. `wipe`: данные Android удалены (оставлены `linux`, `nvram`, `BT_Addr`); `old-rootfs`: Alpine удалён. Свободно 9,5 ГБ из 12,9 (было 1,7).
- Копии: `backup/alpine-rootfs-old-20261209.tar.gz` (115 081 файл, сверено), `backup/android-nvram-20261209.tar` (nvram + misc/wifi).
- Наш образ в слоте boot (md5 совпал) НЕ загрузился: цикл перезагрузок ~24 с, до USB-гаджета ядро не доходит (вероятно, LK в обычном режиме ведёт себя иначе — нужна отладка). Пользователь вывел кнопками Vol↑+Power; в boot возвращён стоковый Lineage (`restore-boot`).
- mtkclient (GitHub bkerler/mtkclient, f591dcf) + правило udev от пользователя: чтение eMMC через окно предзагрузчика работает; после сеанса планшет висит в DA до отключения USB. Выход из DA обнулил RTC (2010-01-01), chrony восстановил время.
- `flash_from_linux.sh` больше не требует Android.

## 2026-12-09 (вечер): автономная доводка Linux по плану

- **Инцидент**: тест нового драйвера звука повесил планшет (одно ядро в «scheduling while atomic» — стоп потока из IRQ
  трогал PMIC через pwrap), WDT не сработал — его кормил процесс на другом ядре. Пришлось просить пользователя нажать Power.
- **Самовосстановление**: в ядре детектор жёстких блокировок buddy, `panic=10`, `softlockup_panic=1`, `nmi_watchdog=panic`,
  pstore/ramoops (1 МиБ @0xbaf00000, DT); sysctl `90-zh960` (panic, hardlockup/softlockup/oops/rcu_stall → паника;
  у Alpine по умолчанию `kernel.panic = 120`); `/etc/local.d/20-zh960-pstore.start` переносит журнал в `/var/log/pstore/`.
  Проверено: `sysrq-c` → Linux через 46 с; тестовый модуль, блокирующий CPU3 с выключенными IRQ → CPU2 заметил за 10 с
  (тогда без hardlockup_panic паника пришла по soft lockup CPU0 на 76-й с) → Linux. Затем реальный сбой звука — сам вернулся.
- **Звук** (`mt6582-afe.c`): 8–48 кГц; запись с микрофона (VUL; ошибка: VUL_END/VUL_CUR были перепутаны → EIO);
  встроенный микрофон — MIC1, MIC2/3 пусты; PGA шаг 6 дБ (замер), по умолчанию +24 дБ; дуплекс (тон 1 кГц из динамика
  слышен в микрофоне, уровень линейно следует громкости); threaded IRQ + nonatomic PCM; флаг hw_on + synchronize_irq
  (ISR не трогает регистры без клока); debugfs regs. 40 циклов открытия/закрытия с дуплексом — без ошибок. UCM2-профиль.
- **CPU** (`zh960-cpufreq.c`): переключение ARMPLL по стоковому `mt_cpufreq_set` (MAINPLL на время смены PCW).
  Загрузчик ставит 1040 МГц (ARMPLL_CON1 0x000a0000) и VPROC 0x48 = 1,15 В → таблица 598/747,5/1040 без смены напряжения.
  Проверено: время счёта обратно пропорционально частоте (62,0/50,4/36,2 с), 13 тыс. переключений под нагрузкой 4 ядер.
- **Wi-Fi**: драйвер ищет NVRAM в `/etc/firmware/nvram/WIFI` — положили копию → MAC 00:08:22:xx:xx:xx, IP 192.168.1.42;
  `wifi.powersave=3`: пинг 1,5 мс → ~67 мс после простоя, без потерь.
- **Зарядка** (`mt6323-charger.c`): шунт 200 мОм (сток `CUST_R_SENSE` для зарядки PMIC; было 68 → показывали 1,3 А вместо
  ~0,45); NTC 10 кОм — таблица найдена в бинарнике стокового ядра (`stockboot/vmlinux.raw` @0xc04b24), подтяжка 16,9 кОм
  (эталон MTK; в исходниках нет — выбрана как дающая наибольшую оценку температуры) → `temp`/`health`, стоп > 50 °C;
  uevent только при изменениях; ток 650 мА от адаптера (`zh960-sensors`, признак — USB-хост не сконфигурировал гаджет за 10 с).
- **Кнопки по прерыванию**: EINT 25 (PMIC) → SPI 113 (`LEVEL_HIGH` через sysirq), канал — домену AP (`D0_EN`); путь
  проверен программным запуском. Шторм из-за BVALID_DET, оставленного загрузчиком в INT_CON0, → разрешаем только кнопки.
  Режим `mt6323_charger.key_irq`, по умолчанию выкл. — нажатия должен проверить пользователь.
- Чистка: pinmux одной строкой, debugfs `scanout` (дамп экрана) только в отладочной сборке; `nura_healthcheck.sh` больше
  не делает `apk fix` всерьёз (только `--simulate`).
- Не сделано и почему: температура SoC (2.5) — нет формулы калибровки efuse в доступных исходниках; vblank по IRQ (3.1) —
  риск для дисплея, нужен отдельный подход «модулем»; топливомер (2.2) и калибровка (2.3) — нужен разряд без USB.
- Испытание 24 ч запущено 16:31 (`scripts/nura_endurance.sh`, лог `logs/endurance-20261209-1631.log`).
- Память (вечер): Nautilus удалён (`apk del`, 22 пакета, вместе с индексатором localsearch/tinysparql); GNOME Software
  удалить нельзя (его требует `postmarketos-ui-phosh`) — ярлык скрыт (`/usr/share/zh960/applications` первым в
  `XDG_DATA_DIRS`), служба `apk-polkit-server` и `sleep-inhibitor` убраны из автозапуска; Bluetooth оставлен (2,4 МБ).
  zram → zstd (замер на настоящем свопе: −25 % памяти, в 3–4 раза медленнее). Панель HA: лимиты памяти WebKit
  (`MemoryPressureSettings`, 250 МБ: чистка с 150, перезапуск страницы с 300), кэш DOCUMENT_VIEWER; в покое панель
  ~205 МБ, страница ~135 МБ; `WEBKIT_DISABLE_COMPOSITING_MODE=1` памяти не экономит (замер). Xfce/MATE/Sxmo в зеркале нет.
- Разведка частот (только чтение): ARMPLL 1040 МГц, MAINPLL 1092, UNIVPLL 1248, MMPLL 1001 (CON0=0x111), MUX_MFG = 1.
  Стоковое ядро (`vmlinux.raw` @0xbe485c) содержит 7 таблиц OPP по бинам efuse: верх 1300/1690/1599/1495/1391/1196/1092 МГц,
  1300 МГц при 1,25 В, 1196 при 1,20, 1040 и ниже при 1,15 В. Резервы: lk_reserved 24 МиБ (0xbc000000) и framebuffer
  LK 29 МиБ (0xbe300000) — кандидаты вернуть в ОЗУ после проверки (см. PLAN).

## 2026-12-12 (автономная работа)
- Суточный тест (09–10.12) разобран: 23 замера, паник нет, MemAvailable ~385 МБ ровно, своп не растёт (PLAN A.1).
- **Ограничение заряда** (A.6): `mt6323-charger` получил `charge_control_end_threshold` и `charge_behaviour`, CV-коды берутся из таблицы стока
  (4,20/4,15/4,10/4,05/4,00/3,90/3,85 В; код 15 = 2,2 В не использовать). Замер при пороге 80 %: батарея сошла с 4,24 В нагрузкой до плато
  4,017 В, ток 95–225 мА = нагрузка → зарядник держит батарею «в плаву». Служба `zh960-charge` (80 %), UPower: PowerOff на 4 %.
  «Отключить драйвер зарядки» для тестов не годится: драйвер встроен и отдаёт кнопки питания/VOL+.
- **Серверный режим** (трек S): пакет `zh960-ui-kiosk` (phoc без оболочки + stevia + `zh960-ha --kiosk`, `zh960-mode`, `zh960-screen`);
  память: S used 409 / avail 407 МБ, F 352 / 458 МБ (цель ≥600 МБ достигнута не была: цена — WebKit 183 МБ + панель 92 МБ).
- Ядро #88: `DRM_MT6582_OVL_DEBUG` (скриншоты через debugfs `scanout`), `FUSE_FS=m`, workqueue-исправление. Пакет ядра r7 = образ.
- Грабли: ssh на планшет — только `scripts/sh6.sh`; новая служба OpenRC не стартовала из-за устаревшего кэша (`rc-update -u`);
  PIL на ПК нет — `shot.py` (чистый Python) переводит дамп `scanout` в PNG.
- BLE-сканирование через connsys BT работает (`bluetoothctl scan on` видит LE-устройства); интеграция HA Bluetooth не проверялась.
- **Тач/панель (2026-12-17):** калибровка v2 по сырым отсчётам (83 точки), растяжка края в драйвере silead (патч 0009, ядро #90), русская раскладка ОСК, ondemand up_threshold 40, лёгкая панель S (lite-JS, D-Bus-заглушки, пакеты ui-kiosk r5 и ha-panel r3), сторож `zh960-lowbatt`. Пакет ядра r9.
- Zigbee: на планшете нет радио 802.15.4 (MT6627 = Wi-Fi/BT/FM/GPS); путь — USB-стик через USB-host/OTG (PLAN C.6) + zigbee2mqtt/ZHA.
- **Нативная панель и BLE (2026-12-17):** `zh960-panel` (GTK3 без WebKit, вход через OAuth HA, WebSocket) заменила WebKit-панель в режиме S по умолчанию (RAM used 448 → 317 МБ); `zh960-ha --back`; Bluetooth в HA (`bluetooth:`, aiousbwatcher/serialx/xiaomi-ble/bthome-ble, shim Cryptodome), HA видит LYWSD03MMC.
- **USB-host (2026-12-17):** по дизассемблированию стокового ядра найдены VBUS = GPIO12 и ID = GPIO17; драйвер `zh960-otg`, musb в OTG, PHY `set_mode`, ядро #91 (пакет r10), модули USB-serial. Измерено программное декодирование: 720p H.264 1,8× реального времени. Разобраны камеры/3G/GPS/FM/наушники — причины, почему не сделаны (STATUS, ловушка 47).

## 2026-12-17 (вечер): ACCDET, FM, GPS
- `mt6582-afe`: детект джека по ACCDET, UCM `Headphones`; пакеты ядра r11 / device r30 (образ #91 не менялся).
- FM-чип поднят (fmctl), звукового тракта нет. GPS: стоковый движок запускается в chroot, NMEA пока нет (STATUS 48–50).

## 2026-12-17 (поздний вечер): Android возвращён для исследования
- Copy /data → `backup/data-linux-20261217.tar.gz`; Android поднят с рабочим adb (файлы в /data из Linux); снят пакет данных в `research/android-live/` (камеры GC2355/GC030A, модем, кодеки, GPIO, логи).
- GPS: mnld+libmnl в chroot запускается и качает DSP, ответа чипа нет (STATUS 50). ioctl 9/10 в stp_chrdev_gps.c, пакет ядра r12.

## 2026-12-17 (ночь): итоги исследования
- GPS: проверено, что остановка bluetoothd/HA не снимает молчание чипа (BT-функция WMT остаётся `b:2` из-за `stpbt-vhci-bridge`). Сняты логи WMT Android (dm_gps2), дампы AFE при FM, GPIO камер. Сервисы bluetooth и homeassistant возвращены.

## 2026-12-18: SD-карта и GPS
- DT: регуляторы `vmc`/`vmch` и узел `mmc1` (MSDC1, 4 бита, 25 МГц, `broken-cd`); патч 0010 глушит предупреждения опроса пустого слота; ядро #93 (образ `images/test_boot.sd-1218.img`, откат — `test_boot.otg-1217.img`). Без карты проверен только пробный запуск контроллера.
- GPS: выключение BT-функции WMT (`b:0`, как в Android), задержка после включения, PSM вкл/выкл — чип GPS по-прежнему молчит; STP-кадр подтверждается, ответа GPS нет.
- Диск: удалены старые образы и копии rootfs.
