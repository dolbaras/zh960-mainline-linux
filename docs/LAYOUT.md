# Разметка eMMC (layout v2)

Ядро режет eMMC само: `CONFIG_CMDLINE_PARTITION=y`, параметр в `bootargs` DTS
(`kernel/mt6582-jlinksz-zh960.dts`):

```
blkdevparts=mmcblk0:15M@57M(recovery),6144M@1436M(linux),1536M(system),256M(vendor),128M(cache),-(adata)
```

| узел | имя | размер | назначение |
|---|---|---|---|
| mmcblk0p1 | recovery | 15 МиБ @ 0x3900000 | слот recovery MTK: сюда пишется наш образ (ядро + initramfs); LK грузит его как «recovery» |
| mmcblk0p2 | linux | 6144 МиБ | ext4 (метка `zh960-linux`), монтируется как `/data` в initramfs: `/linux/nura` (rootfs Nura), флаги, `/android/{ramdisk.img,flavor}`, `/linux/fox/ramdisk.img` |
| mmcblk0p3 | system | 1536 МиБ | Android `/system` (сырой образ ext4) |
| mmcblk0p4 | vendor | 256 МиБ | Android `/vendor` |
| mmcblk0p5 | cache | 128 МиБ | Android `/cache` (formattable) |
| mmcblk0p6 | adata | остаток (~5,5 ГиБ) | Android `/data` (форматирует сам Android, `formattable`) |

Область начинается с 0x59c00000 (адрес Linux) и тянется до конца диска (13592 МиБ). Таблица MTK/LK, `boot`, `logo`
и защита записи не затрагиваются.

## Android видит разделы так

* Первый этап init берёт fstab из device tree (`/proc/device-tree/firmware/android/fstab`) — в DTS
  `dev = /dev/block/platform/soc/11230000.mmc/by-name/{system,vendor}`.
  **Нельзя писать `/dev/block/mmcblk0p3`:** у раздела есть PARTNAME (из blkdevparts), init ищет uevent по имени раздела
  и ждёт 10 с, затем перезагружается в bootloader («partition(s) not found in /sys»).
* Второй этап — `fstab.zh960` (тот же by-name, `/data` = `adata`, `/cache` = `cache`).
* Одновременно живёт один вариант Android (PE или LOS): `/data/android/flavor`. `zh960_pack.sh` пишет `android/` с файлом `flavor`.

## Параллельное и раздельное существование

* Linux (Nura) и Android делят только p2 (Android видит его как `/hostdata`, нужен для CONSYS-модулей, прошивок, флагов).
* Только Linux: Android-разделы p3–p6 не нужны. Только Android: p2 всё равно нужен (там ramdisk и модули), Nura можно не ставить.
* Выбор ОС при загрузке: `boot_default` (nura|android|pe|los), одноразовый флаг `android_mode`, защита `android_failed`
  (Android не создал `android_ok` за 15 минут → сброс → Nura). VOL+ при включении → Fox, VOL− → аварийный recovery.

## Старая разметка (layout v1)

Один ext4 на смещении 0x59c00000 (loop). Поддержана в `boot.sh` только для Nura (`LAYOUT=1`); Android там недоступен.
Миграция выполнена 2026-12-19/20: резервная копия `~/build/zh960/backup/nura-migrate-20261219.tar`
(каталоги linux, nvram, BT_Addr, ssh); p2 форматирован статическим `mke2fs` (e2fsprogs 1.47, собран на ПК,
`~/build/zh960/e2fs/b/misc/mke2fs`; нужен `-F` и `</dev/null`), в initramfs mke2fs не помещается (образ ограничен 15 МБ).

## Отладка загрузки Android

Флаг `/data/linux/android_debug` включает в `boot.sh`: `set -x` в `boot.trace`, захват `/proc/kmsg` в `early_kmsg.txt`
(предыдущий — `early_kmsg.prev.txt`) и `mount -o remount,sync /data` — без синхронной записи последняя секунда перед
мгновенным сбросом (перезагрузка из init Android) теряется. Сервисы Android пишут `android_kmsg.txt`, `android_logcat.txt`.
