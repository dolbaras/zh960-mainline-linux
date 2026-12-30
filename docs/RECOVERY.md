# Recovery ZH960: OrangeFox + аварийное recovery

Два уровня (разметка — docs/LAYOUT.md):

1. **OrangeFox 12.1** (`fox/device` → `device/jlinksz/zh960` в дереве `~/build/zh960/fox/12.1`) — полноценное recovery:
   резервные копии разделов, файловый менеджер, терминал, установка zip, форматирование, adb. Загружается нашим initramfs
   как ramdisk (`/data/linux/fox/ramdisk.img`, gzip-cpio из `ramdisk-recovery.img` сборки), ядро — наше 7.4 из слота recovery.
2. **Аварийное recovery** (`initramfs/recovery.c`, `recovery.sh`) — маленькое меню на fb внутри initramfs: работает даже без
   раздела Linux; сеть по USB (10.55.0.2, telnet :23), установка пакета `scripts/zh960_pack.sh` по nc (`zh960_recovery_install.sh`).

## Как войти

| Способ | Результат |
|---|---|
| VOL+ сразу после включения (первые ~1,5 с) | OrangeFox |
| VOL− сразу после включения | аварийное recovery (меню на экране + telnet) |
| из Nura: `touch /data/linux/fox_mode; reboot` (или `zh960-bootmode`) | OrangeFox, один раз |
| из Nura: `touch /data/linux/recovery_mode; reboot` | OrangeFox, при его отсутствии — аварийное |
| не смонтировался `/data` (p2) | аварийное recovery само |

Сторож: перед запуском Fox `boot.sh` ставит срок 15 минут (`android_guard`), Fox создаёт `/hostdata/linux/android_ok` на `on boot`
(`init.recovery.zh960.rc`); не создал — WDT перестаёт кормиться → сброс → Nura.

## OrangeFox на этом железе (особенности)

* Ядро и initramfs наши; Fox получает **чистые** /proc /sys /dev (`enter_ramdisk … fresh`): init Android 12 сам монтирует их на первом этапе и без этого падает.
* Графика — fbdev (fb0 RGB565 800×1280, DRM-эмуляция), тема `portrait_hdpi`, подсветка `/sys/class/backlight/lcd-backlight`.
* ashmem в ядре нет → в `init.recovery.zh960.rc` заданы `ro.vndk.version=31`, `sys.use_memfd=true` (libcutils берёт memfd).
* `TARGET_USES_64_BIT_BINDER := true` обязательно (libbinder Android 12 не собирается с 32-битным binder; без комментария в конце строки: пробелы портят значение).
* Сервис `charger` из TWRP переопределён без `critical` (иначе при падении init уходит в «reboot bootloader» и планшет молчит).
* Тач: та же матрица калибровки, что в Android (`/hostdata/linux/touch_calib`, по умолчанию run3).
* USB: configfs-гаджет `ffs.adb` + `ecm.usb0` (MAC как у Nura), serial `0123456789ABCDEF`; `adb -s 0123456789ABCDEF shell`, либо сеть usb0 10.55.0.2 (`service.adb.tcp.port=5555`).
* Разделы в `recovery.fstab`: /data=p2 (Linux), /system=p3, /vendor=p4, /cache=p5, /adata=p6, SD `mmcblk1p1`.

## Сборка Fox

```
cd ~/build/zh960/fox/12.1; cp -a <проект>/fox/device/. device/jlinksz/zh960/; cp ~/build/zh960/out/kernel.mtk device/jlinksz/zh960/prebuilt/zImage
# lunch запускать БЕЗ конвейера (| tail) — иначе переменные теряются в подоболочке и соберётся aosp_arm
. build/envsetup.sh; lunch twrp_zh960-eng; mka recoveryimage
# ramdisk для планшета: out/target/product/zh960/ramdisk-recovery.img → /data/linux/fox/ramdisk.img
```

Установка ramdisk на планшет: из Nura `cat > /data/linux/fox/ramdisk.img`, из Fox — `adb push … /hostdata/linux/fox/ramdisk.img`; пакетом: `scripts/zh960_pack.sh --fox ramdisk.img`.

## Аварийное recovery (меню)

Касание или VOL+/VOL−/POWER. Пункты: Boot Linux / Boot Android / Boot Fox, Default OS (nura↔android), Install package (USB net / SD),
Wipe Android data, Format Linux partition (нужен mke2fs — в busybox его нет, есть в Fox), Logs, Reboot, Power off.

### Формат пакета (tar, обязателен `MD5SUMS`)

```
android/{system,vendor,ramdisk}.img [flavor] [WIPE]   # system→p3, vendor→p4, ramdisk→/data/android; при смене flavor/WIPE стираются cache/data
linux/nura.tar.gz                                     # → /data/linux/nura
fox/ramdisk.img                                       # → /data/linux/fox
overlay-nura/                                         # поверх rootfs Nura
recovery-slot.img                                     # → p1 (слот recovery), с проверкой md5
```

Сборка: `scripts/zh960_pack.sh [pe|los] [--kernel [img]] [--linux rootfs.tar.gz] [--fox ramdisk.img] [--wipe] [-o file]`.
Быстрая заливка отдельных образов Android без пакета: `scripts/a9_deploy_parts.sh <pe|los> [vendor] [system] [ramdisk]`.
Запуск Android со сторожем связи: `scripts/zh960_try_android.sh`.

### Fox: USB-сторож (итог 2026-12-20)

Раньше adb в Fox пропадал на 26-й секунде и не возвращался. Причины (найдены по журналу ядра прошлой загрузки, `/data/linux/early_kmsg.prev.txt` из Nura):
1. TWRP-init по `sys.usb.config=none` убивает adbd, а `write UDC none` в нашем ядре не отвязывает UDC → гаджет остаётся привязанным без функций.
2. Сервис `zh960_usbkeep` вообще не стартовал: init-ошибка «no domain transition from u:r:init:s0» для `/system/bin/sh` (tmpfs). Лечится `seclabel u:r:recovery:s0` в сервисе.
3. Сторож теперь пересобирает гаджет (`echo "" > UDC`, запуск adbd, повторная привязка), если UDC пуст ИЛИ adbd не running; дополнительные триггеры `on property:sys.usb.config=none|adb`.
4. fbcon ядра печатал avc-спам поверх GUI TWRP (один fb0): `vtcon1/bind=0` и `printk=1 1 1 1`.

Результат: adb стабилен (проверено >100 с), usb0 10.55.0.2, экран чистый (`research/recovery/fox_ui_clean.png`).
Быстрая замена rc/скрипта без пересборки AOSP (там ccache read-only в песочнице): `scripts/fox_repack.sh out.img` → `scripts/zh960_try_fox.sh out.img`.
В TWRP-статусбаре у батареи нет цифры (health HAL), косметика.
