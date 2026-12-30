#!/bin/bash
# Быстрая замена скриптов/rc в готовом ramdisk Fox без пересборки AOSP (полная mka recoveryimage = ~13 тыс. целей).
# Берёт ramdisk-recovery.img из сборки, накладывает fox/device/recovery/root/{init.recovery.usb.rc,system/bin/zh960_usb.sh} из проекта.
# usage: scripts/fox_repack.sh [out.img]   → потом scripts/zh960_try_fox.sh out.img
set -e
SRC=$(cd "$(dirname "$0")/.." && pwd)
IN=$HOME/build/zh960/fox/12.1/out/target/product/zh960/ramdisk-recovery.img
OUT=${1:-${TMPDIR:-/tmp}/ramdisk-fox-repacked.img}
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
zcat "$IN" | (cd "$W" && cpio -idm --no-absolute-filenames 2>/dev/null)
P=$SRC/fox/device/recovery/root
cp "$P/init.recovery.usb.rc" "$W/init.recovery.usb.rc"
cp "$P/system/bin/zh960_usb.sh" "$W/system/bin/zh960_usb.sh"; chmod 755 "$W/system/bin/zh960_usb.sh"
(cd "$W" && find . | cpio -o -H newc --quiet 2>/dev/null | gzip -9 > "$OUT")
echo "готово: $OUT"
