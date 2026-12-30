# Android 9 на mainline-ядре 7.4 (трек D): PixelExperience 9 и LineageOS 16.0

Цель (2026-12-18, решение пользователя): собрать **обе** прошивки на Android 9 — **PE** (PixelExperience, ветка `pie`) и **LOS** (LineageOS 16.0) — для ZH960 на нашем ядре 7.4, без стоковых блобов MTK там, где есть открытая замена. Опыт сборки — проект gta4l (`DEV/android/tab-a7-gta4l`: PE 11 + LOS 18.1, `~/build/tab-a7-gta4l`).

Статус и порядок работ — в таблице внизу; ловушки и решения — в разделе «Что узнали».

## Сборочное окружение
- Хост — Ubuntu 24.04: для Android 9 не годится (нет python2/libtinfo5, старые prebuilt-инструменты). Собираем в **Ubuntu 18.04 без root и без docker**: `scripts/a9_env.sh` (bwrap + пользовательское пространство имён; `-r` — «root» для `apt`, пакеты ставятся через `fakeroot-tcp apt-get`). Корень: `~/build/zh960/a9/chroot18`, деревья и ccache видны внутри по тому же пути.
- Деревья: `~/build/zh960/a9/pe` и `~/build/zh960/a9/los` (путь без пробелов — soong/kati ломаются на пробелах). Скачивание — `scripts/a9_sync.sh pe|los` (лог `~/build/zh960/a9/logs/sync-*.log`, маркер `.DONE`).
- Как в gta4l: `systemd-oomd` выключен (иначе при давлении памяти убивает всю сессию вместе со сборкой), долгие задачи — фоном, `nice`, `-j6`, `ionice -c2 -n7` для упаковки.
- Свободное место: PE ≈ 80–90 ГБ исходников + 40–60 ГБ `out`, LOS — столько же. Для сборки по очереди хватает ~350 ГБ.

## Архитектура загрузки (без переразметки eMMC)
Стоковые разделы остаются как есть (`boot` не трогаем). Android, как и Nura, запускается из слота recovery:
1. LK грузит наш образ (ядро 7.4 + DTB + мини-initramfs) — тот же, что у Nura.
2. initramfs монтирует `/data` (раздел userdata) и по флагу (`/data/android/boot_android`, затем — по BCB/кнопке) выбирает: Nura (loop-образ rootfs) или Android.
3. Для Android initramfs поднимает loop-устройства из файлов `/data/android/{system,vendor,userdata}.img`, делает `system` корнем (system-as-root) и передаёт управление `init` Android (`switch_root`). Fstab Android — через `/fstab.zh960` в корне system.img или узел DT `firmware/android/fstab`.
4. Графика — открытый стек: `lima` (Mesa 21+/22+, бэкпорт под Android 9) + `drm_hwcomposer` + `minigbm`. ION и ashmem в ядре нет и не нужны (K.2: `libcutils` на memfd).
5. Железо без блобов стока: звук — tinyalsa по нашей карте `mt6582-afe`; питание/батарея — `power_supply`; подсветка — `backlight`; сенсоры — IIO da217; Wi-Fi — `wlan_gen2` (cfg80211) + wpa_supplicant; Bluetooth — `/dev/stpbt` через наш `stpbt-vhci-bridge` (vhci) + штатный стек Android; USB (adb/MTP) — configfs + FunctionFS; GPS/камеры/модем — по мере готовности соответствующих драйверов (см. STATUS 48–57).

## Ядро (K.1)
`kernel/android.config` — фрагмент опций Android 9 (binder, cgroups, PSI, BPF, SELinux, netfilter для netd, FUSE и т. д.), подключён в `scripts/build_test_boot.sh`. Модулями остались `cfg80211/mac80211/bluetooth/USB-configfs`, чтобы не менять поведение Nura. Лимит раздела recovery — 15,7 МБ образа: при превышении — сжатие ядра LZMA.

## Что узнали
- **binder в ядре 7.4 — только Rust** (`ANDROID_BINDER_IPC_RUST`, C-версии в дереве нет): для Android нужен `CONFIG_RUST=y`, а значит `rustc` ≥ минимальной версии ядра, `bindgen` и `rust-src` (ставятся без root: `rustup component add rust-src`, `cargo install --locked bindgen-cli`). Без этого `/dev/binder` не появится и Android не стартует. Устройства создаются только при монтировании **binderfs** (`mount -t binder binder /dev/binderfs`), прямых `/dev/binder` нет — монтирование и симлинки лежат в `init.zh960.rc` (`on init`). Проверено на ядре #96.
- **Нумерация MMC.** С SD-узлом `mmc1` порядок регистрации хостов может поменяться (eMMC стал `mmcblk1`, initramfs и скрипты прошивки с `/dev/mmcblk0` не нашли userdata). Исправлено `aliases { mmc0 = &mmc0; mmc1 = &mmc1; }` в DTS (ядро учитывает алиасы). Если планшет завис в «аварийной» оболочке initramfs (ssh нет, telnet на 10.55.0.2:23 есть) — образ можно прошить прямо оттуда: `nc` с ПК, md5, `dd of=/dev/mmcblk? seek=0x3900000/2048`.
- **Модули должны быть развёрнуты после КАЖДОЙ сборки ядра, и именно в момент, когда планшет доступен по ssh** (сообщение `Connection refused` в конце `nura_deploy_modules.sh` = модули не доехали). `nura_deploy_modules.sh; flash_from_linux.sh` через `;` опасно — при сбое первого шага образ всё равно прошьётся.
- **connsys и PM_WAKELOCKS:** при `CONFIG_PM_WAKELOCKS=y` код connsys шёл по ветке со старым API (`wakeup_source_init/trash`); переведён на `wakeup_source_register/unregister` (указатель вместо встроенной структуры).
- **Фоновые задачи среды** убиваются через 30 мин, если не задан больший `timeout` (до 7 200 000 мс); `setsid nohup` из вызова не переживает его окончания.
- **Диск — HDD:** две тяжёлые задачи (`repo sync` + сборка) делят один диск и тормозят друг друга в разы; тяжёлые шаги лучше ставить в очередь (приостановка `kill -STOP`/`-CONT`).
- **Mesa:** в дереве PE 9 — Mesa 17.0.4 (нет `lima`). В Android 11 (gta4l: `~/build/tab-a7-gta4l/pe11/external/mesa3d`) — Mesa 20.3.4 со сборкой через Android.mk и драйвером `lima`, плюс `external/minigbm`: бэкпорт в Android 9 — основной путь для D.2.
- Окружение проверено: `lunch aosp_arm-eng` в Ubuntu 18.04 (bwrap) на дереве PE 9 даёт `PLATFORM_VERSION=9`, `BUILD_ID=PQ3A.190801.002`.

## Порядок работ
| # | Шаг | Статус |
|---|---|---|
| 1 | Окружение Ubuntu 18.04 (bwrap, fakeroot), пакеты сборки | ✅ (lunch работает) |
| 2 | Скачивание PE `pie` и LOS `lineage-16.0` | PE ✅ (664 проекта), LOS идёт |
| 3 | Фрагмент ядра K.1, проверка, что Nura загружается | ✅ ядро #96 (Rust binder, 15,19 МБ из 15,73) загружается, Nura цела; `mount -t binder` даёт binder/hwbinder/vndbinder (проверено на планшете) |
| 4 | `device/jlinksz/zh960` (BoardConfig, product, init, fstab, sepolicy permissive) для PE и LOS | заготовка в `android9/device/jlinksz/zh960` (не собиралась) |
| 5 | memfd-замена ashmem в libcutils / libbinder / hidl allocator | не начат |
| 6 | Графика: Mesa lima + drm_hwcomposer + minigbm для 9 | не начат |
| 7 | HAL: аудио, свет, питание, сенсоры, health, Wi-Fi, BT, USB | не начат |
| 8 | initramfs: выбор Nura/Android, loop-образы | не начат |
| 9 | Первая сборка `system.img`, запуск до adb/logcat, затем до лаунчера | не начат |
| 10 | Android Go-профиль (1 ГБ ОЗУ), zram, lmkd | не начат |


## Графический стек и ashmem (2026-12-19)

Всё собирается скриптами `scripts/a9_link.sh` (копирует дерево устройства + overlay + правки) и `scripts/a9_build.sh <pe|los> [цели]`; `a9_link.sh` нужно гонять после каждого `repo sync` (он идемпотентен).

- `android9/local_manifests/zh960-gfx.xml` подменяет `external/mesa3d` (20.3.4, есть lima), `external/libdrm` (2.4.99) и добавляет `external/minigbm` из `android-11.0.0_r46`.
- Правки под soong/clang Android 9 (в `a9_link.sh`): убраны свойства `visibility`, `recovery_available`, `export_system_include_dirs`, модуль `prebuilt_etc` libdrm; `-Werror` в `Android.common.mk` Mesa; поля `validateBufferSize/getTransportSize` и `memfd_create` в minigbm.
- В устройстве: `PRODUCT_SOONG_NAMESPACES += external/mesa3d`, `M4 := /usr/bin/m4`, `TARGET_GAPPS_ARCH := arm`.
- `android9/overlay/system/core/libcutils/ashmem-dev.cpp` — ashmem поверх memfd (все потребители — `ashmem_*` из libcutils; `/dev/ashmem` в коде Android 9 больше нигде не открывается).
- Собрано для PE9: `libcutils`, `libGLES_mesa`, `gallium_dri.so`, `gralloc.minigbm.so` (vendor/lib).

## Первая полная сборка PE9 (2026-12-19)

`scripts/a9_build.sh pe droid` собирает образы за ~1 ч 45 мин (j6, HDD): `system.img` 1,36 ГБ, `vendor.img` 14,8 МБ, `ramdisk.img` 1,7 МБ (с `init`), `userdata`/`cache`. Что пришлось поправить: `drm_hwcomposer` (константы поворота libdrm 2.4.99), `PRODUCT_USE_PROFILE_FOR_BOOT_IMAGE := false` (profman без списка APK), `WITHOUT_CHECK_API=true` (PE добавляет публичные поля Settings.System), продукт обязан наследовать `$(SRC_TARGET_DIR)/product/full_base.mk` — без него в образе только 16 бинарников и нет `init`.

## Запуск Android 9 на ядре 7.4 (2026-12-19, ход отладки)

Цикл отладки: `scripts/a9_cycle.sh pe [fast]` (fast — без пересборки ядра). Журналы Android пишутся на `/data/linux/android_{kmsg,logcat}.txt` (виден из Nura после возврата), копии — в `research/android9-bootlogs/` (в публичный репозиторий не отдавать).

- **Защита загрузки**: boot.sh пишет `/data/linux/android_guard` (дедлайн uptime+900 с), флаг `android_mode` одноразовый; Android сообщает об успехе записью `/hostdata/linux/android_ok` (`sys.boot_completed=1`). Если за 15 мин не сообщил — feeder-процесс в init.c перестаёт кормить WDT, планшет перезагружается в Nura (`android_failed`).
- **binder**: в 7.4 только Rust binder, устройства живут в binderfs (`mount binder binder /dev/binderfs`, симлинки `/dev/binder` и т. д. — в `init.zh960.rc`); протокол 8 (64-бит `binder_size_t`) ⇒ в `BoardConfig.mk` `TARGET_USES_64_BIT_BINDER := true`; баг Rust binder на 32-бит (`BC_FREE_BUFFER` читал `usize`) — патч `kernel/patches/0011-binder-rust-32bit-free-buffer.patch`.
- **first-stage mount**: Android 9 монтирует `/system` и `/vendor` по fstab из дерева устройства (`firmware/android/fstab` в DTS, loop1/loop2), `androidboot.*` — в `chosen/bootargs` DTS.
- **cgroup v1** (`MEMCG_V1`, `CPUSETS_V1`), **iptables для netd** (нужны `NETFILTER_XTABLES_LEGACY` + `IP_NF_IPTABLES_LEGACY`, иначе `IP_NF_FILTER/NAT/MANGLE` молча не включаются).
- **stdio**: `init.c` не должен оставлять открытым fd `/dev/tty0` (утекает в zygote → «Not whitelisted : /dev/tty0», system_server не стартует); перед `switch_root` stdio перенаправляется в `/dev/null`.
- **Графика**: `gralloc.minigbm` должен лежать в `vendor/lib/hw` (иначе используется fb-gralloc, SurfaceFlinger падает); имя DRM-драйвера дисплея в ядре — `mediatek` (а не `mt6582-ovl-drm`) ⇒ backend minigbm назван так; render-узел `renderD128` принадлежит GPU (lima), у дисплея только `card0` ⇒ `cros_gralloc_driver` (overlay) открывает ещё `card*`; `drm_hwcomposer` (`platformdrmgeneric.cpp` в overlay) импортирует буферы по layout `cros_gralloc_handle`, а не старого drm_gralloc. `hwcomposer.drm.so` лежит в **system**, так что для правок hwc нужен `systemimage`.
- **USB gadget Android**: `ffs.adb` + `ecm.usb0` (MAC как у Nura), `usb0` = 10.55.0.2/24 внутри Android, `service.adb.tcp.port=5555`; ключ хоста для adb — `/data/linux/adb_keys` → `/adb_keys` (копирует boot.sh). **Открытая проблема**: adb по USB остаётся `offline`. Эксперименты в Nura (configfs + FunctionFS-эхо, `/tmp/ffsecho`) показали: на musb пакет OUT, пришедший, когда в конечной точке нет поставленного запроса, теряется (adbd читает заголовок 24 байта и payload отдельными запросами) — при нескольких одновременных запросах чтения всё работает. Нужна правка musb (или обход) — см. STATUS.

### Загрузка до `sys.boot_completed=1` достигнута (2026-12-19 13:44 EET, ядро #113)

Что ещё пришлось поправить (все пункты в дереве проекта):

- **fd-утечки в zygote**: помимо `/dev/tty0` утекал `/dev/watchdog` (feeder-процесс держит свою копию, а PID 1 перед `exec boot.sh` закрывает fd 3..255).
- **`ro.crypto.state`**: без него не срабатывает триггер `zygote-start` ⇒ в `on fs` стоит `setprop ro.crypto.state unencrypted` + `trigger nonencrypted` (стартуют `main`-сервисы: installd, keystore).
- **PE жёстко ставит `user_variant := user`** в `build/make/core/main.mk` (adb root отключён, `ro.adb.secure=1`); `a9_link.sh` возвращает `$(filter user userdebug,…)`.
- **сеть adb**: netd стирает адрес usb0, а политика маршрутов Android отбрасывает ответы ⇒ сервис `zh960_usbnet` в цикле возвращает адрес и держит `ip rule add pref 99 to 10.55.0.0/24 lookup main`. `adb connect 10.55.0.2:5555` работает (USB-adb всё ещё `offline`, см. выше), `adb root` работает (userdebug).
- **Графика (lima + minigbm + drm_hwcomposer)**: lima при импорте требует `stride == 4*align(width,16)` и размер ≥ `stride*align(height,16)` ⇒ backend выравнивает и ширину, и высоту до 16; `/dev/dri/card*` 0666 (приложениям нужен card0 для minigbm); **первый открывший card-узел становится DRM master** (аллокатор отбирал master у hwc ⇒ `Commit test pset failed ret=-13`) ⇒ `drmDropMaster` в `cros_gralloc_driver` после открытия card-узла; `sw_sync` берётся из debugfs (`/sys/kernel/debug/sync/sw_sync`), нужен `chmod 0666` в `early-init`; hwc принудительно «client composition» (OVL умеет XRGB8888/ARGB8888/XBGR/ABGR через бит `RGB_SWAP`, RGB565, размер = панель).
- **CMA 64 МиБ** исчерпывается обоями: для tablet-ресурсов (`sw600dp`) обои 2331×1920 ⇒ 3 буфера по 18 МБ. Обои заменены своими 800×1280 в `android9/device/jlinksz/zh960/overlay` (раньше `DEVICE_PACKAGE_OVERLAYS` не был подключён — исправлено в `device.mk`).
- **sdcardfs нет в 7.4**, а `/system/bin/sdcard` в Android 9 — только обёртка sdcardfs ⇒ в overlay (`android9/overlay/system/core/sdcard`) возвращена FUSE-реализация (AOSP до коммита 68e109302), `ro.sys.sdcardfs=false`, `/dev/fuse` 0666, модуль `fuse` грузит boot.sh.
- **Wi-Fi**: CONSYS (модули `mtk_*`, `mtk_stp_launcher`, `wlan_gen2`) поднимает boot.sh из rootfs Nura (`/data/linux/nura`), Android HAL только использует `wlan0` (в BoardConfig нет `WIFI_DRIVER_*` ⇒ HAL считает драйвер загруженным). *Статус: добавлено, проверка — следующий цикл.*
- Горячая замена vendor-библиотек на живом Android: `stop; stop surfaceflinger; stop vendor.hwcomposer-2-1; stop vendor.gralloc-2-0`, `umount` + `mount -o bind /data/local/tmp/<lib> /vendor/lib/hw/<lib>` (после `adb push` inode новый — поверх старого bind монтировать нельзя, только после `umount`), затем `start …`.

Открыто: сенсоры (HAL ищет legacy-модуль `sensors.*`; акселерометр есть в IIO), звук (HAL есть, политика не проверена), BT-HAL, камера/модем/GPS в Android, sepolicy (сейчас permissive), `vold`, LOS 16.0 не развёрнут.

### Единый номер сборки, два варианта на планшете, `adb root` (2026-12-19, вечер)

- **fingerprint**: система показывает диалог «There's an internal problem with your device», если `ro.build.fingerprint`, `ro.vendor.build.fingerprint` и `ro.bootimage.build.fingerprint` различаются (Build.isBuildConsistent). Номер сборки — часть fingerprint, поэтому отдельная пересборка `vendorimage`/`ramdisk` ломала согласованность с уже залитым `system.img`. Теперь `a9_build.sh` экспортирует `BUILD_NUMBER` из `~/build/zh960/a9/<pe|los>.buildnum` (PE: `serj12191203`, LOS: `serj12191225`); новая полная сборка должна обновлять этот файл вместе с заливкой `system.img`.
- **Два варианта**: PE лежит в `/data/android`, LOS — в `/data/android-los`; вариант выбирает файл `/data/linux/android_flavor` (`a9_deploy_images.sh mode-on pe|los`, `a9_cycle.sh pe|los`).
- **`adb root` в Android не использовать**: после него планшет один раз ушёл в жёсткий сброс (WDT, без записи в pstore) — вероятнее всего перезапуск USB-гаджета (та же проблема musb, что и с USB-adb). Для root: `adb -s 10.55.0.2:5555 shell su 0 <команда>` (userdebug).
- **Сенсоры**: `android9/device/jlinksz/zh960/sensors` — legacy HAL `sensors.zh960.so` (акселерометр da217 через IIO, `ACCEL_MOUNT_MATRIX` из Nura).
- **CONSYS в Android**: WMT-драйвер читает `/system/etc/firmware/WMT_SOC.cfg`, wlan — `/etc/firmware/nvram/WIFI`; в initramfs эти каталоги подставляются bind-монтированием из rootfs Nura (без `/system` драйвер отвечает `EPERM`); модули грузятся `insmod` (в busybox initramfs `modprobe -d` не работает).

### Wi-Fi, Bluetooth, features (2026-12-19, вечер)

- **CONSYS переехал в образ Android** (раньше его поднимал boot.sh из rootfs Nura). Прошивка WMT, патчи, NVRAM и `mtk_stp_launcher` лежат в образах (`device.mk`, блок `CONSYS_BLOBS`; блобы берутся из `~/build/zh960/connsys-android`, в git их нет, `a9_link.sh` копирует их в дерево). initramfs грузит только модули (`cmod`: `mtk_btif_drv mtk_stp_wmt_soc mtk_stp_bt_soc mtk_wmt_wifi_soc cfg80211 wlan_gen2`) и задаёт `firmware_class.path`; сервис `zh960_consys` (rc) создаёт узлы `/dev/stpwmt|stpbt|wmtWifi` и запускает launcher, `zh960_consys_wifi` включает Wi-Fi (`echo 1 > /dev/wmtWifi`) → `wlan0`.
- **Ловушки**: в Android 9 init **нет команды `mknod`** (строка в rc молча не выполняется); Android монтирует свой tmpfs на `/dev` — узлы, созданные в initramfs, пропадают; драйверы CONSYS регистрируют chrdev без класса, uevent нет. Узлы создаёт `sh -c "mknod …"` в сервисе.
- **Wi-Fi HAL**: `libwifi-hal` без вендорной таблицы (`init_wifi_vendor_hal_func_table`) возвращает NOT_SUPPORTED — свой минимальный вариант в `android9/overlay/frameworks/opt/net/wifi/libwifi_hal/wifi_hal_fallback.cpp`. wpa_supplicant берёт шаблоны из `vendor/etc/wifi`. Скан сетей в Settings работает.
- **Bluetooth** (`android9/device/jlinksz/zh960/bluetooth/libbt-vendor.c`): `/dev/stpbt` принимает только целый HCI-пакет за один `write()`, а `H4Protocol` HAL пишет тип и тело двумя — поэтому стеку отдаётся `socketpair`, поток-прокси собирает пакеты и пишет их в `/dev/stpbt`. Два «исправления» ответов чипа: в Read Local Extended Features (стр. 1) `max_page=2` → 1 (на запрос стр. 2 чип отвечает 0x30, Bluedroid падает в `hci_packet_parser`), и vendor-команда 0xFD53 (BLE vendor capabilities) получает Command Status «unknown» вместо Complete — переписываем в Complete со статусом (иначе `BLE_START_TIMEOUT`). Трассировка HCI — `-DZH960_BT_TRACE` в `Android.bp`. Адрес берётся у чипа (`00:00:46:…`), `/bdaddr` из boot.sh HAL требует только для старта. *Проверено до включения «Bluetooth: ON»; сопряжение и обмен с реальным устройством не проверялись.*
- **features**: без `android.software.app_widgets` Pixel Launcher падает (`AppWidgetManager == null`) — файл `permissions/zh960_core_hardware.xml` (аналог `tablet_core_hardware.xml` без компаса/GPS/камеры). `ro.opengles.version=131072` (GLES 2.0 у lima) ставится в rc: иначе `reqGlEsVersion=0x0`.
- **PRODUCT_PACKAGES**: имена `libEGL_mesa libGLESv1_CM_mesa libGLESv2_mesa` не существуют, нужен `libGLES_mesa`. В PE модуль когда-то собран вручную, поэтому образ его содержал; чистый LOS без него: SurfaceFlinger «couldn't find an OpenGL ES implementation». Образы собираются из каталога `out/target/product/zh960`, а не из списка установленных файлов.
- Прочее: NPMS (`isUidIdle` null-guard) — нет `xt_qtaguid` ⇒ bandwidth control выключен ⇒ `mUsageStats == null` (патч в `a9_link.sh`, маркер `ZH960_NPMS`); `device/jlinksz/zh960/manifest.xml` — манифест HAL (из `lshal --init-vintf` + wifi.supplicant 1.1); сенсоры — `sensors/` (da217 по IIO).

### Финальная доводка (2026-12-19, ночь; по опыту «финальных версий» gta4l)
* **zram-своп рано**: в `fstab.zh960` строка `/dev/block/zram0 none swap … zramsize=50%`, в `post-fs-data` — `comp_algorithm lz4`, `swapon_all`, `vm.swappiness 100`, `page-cluster 0` (до этого в Android своп не был настроен вовсе: lmkd убивал фон на 1 ГБ).
* **cpufreq**: ondemand `up_threshold 40` (как в Nura). Вариант ART уже `cortex-a7`.
* **Отладка по флагу**: `zh960_logcat`, `zh960_klog`, `zh960_usbtrace` пишут на eMMC только при `/data/linux/android_debug` (`zh960-bootmode debug on|off` из Nura); убрано `persist.adb.trace_mask all`; цикл `zh960_usbnet` реже (5 с).
* **Debloat**: из списков PRODUCT_PACKAGES убираются Turbo, Wellbeing, Android Migrate, GoogleFeedback, Фото, Календарь Google, Camera2, Snap, Traceur, FMRadio, Stk, PrintRecommendationService (`scripts/a9_link.sh`). `LOCAL_OVERRIDES_MODULES` в Android 9 работает только для EXECUTABLES — поэтому sed по спискам. Осторожно: удалённые модули остаются в `out/…/system` от прошлой сборки — удалять каталоги и пересобирать system.img.
* **Осознанно оставлено** (нужно для отладки): userdebug, `ro.debuggable=1`, adb по TCP 5555, SELinux permissive (политика для enforcing — отдельный большой объём работы: binderfs не размечен), usbnet-цикл.
* Пределы: нет cpuidle/SPM (простой = только WFI), PSM чипа CONSYS выключен — энергопотребление в простое выше, чем в Nura в режиме S.
