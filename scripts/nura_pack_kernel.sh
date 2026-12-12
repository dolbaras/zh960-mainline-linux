#!/bin/bash
# Упаковка собранного ядра (+ модули, connsys-модули, dtb) в tar для APKBUILD linux-nura-mediatek-mt6582.
# Перед запуском: scripts/build_test_boot.sh (zImage+dtb), `make modules` в ~/build/zh960/linux и scripts/build_connsys.sh.
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
B=$HOME/build/zh960; K=$B/linux; W=$B/connsys-build; D=$B/nura/dist
REL=$(cat "$K/include/config/kernel.release")
T=$D/pkg; rm -rf "$T"; mkdir -p "$T/boot/dtbs/mediatek" "$T/usr/share/kernel/nura-mediatek-mt6582"
make -C "$K" ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- INSTALL_MOD_PATH="$T/usr" INSTALL_MOD_STRIP=1 modules_install >/dev/null
rm -f "$T"/usr/lib/modules/*/build "$T"/usr/lib/modules/*/source
mkdir -p "$T/usr/lib/modules/$REL/extra"
find "$W" -name '*.ko' -exec cp {} "$T/usr/lib/modules/$REL/extra/" \;
arm-linux-gnueabihf-strip --strip-debug "$T"/usr/lib/modules/$REL/extra/*.ko
depmod -b "$T/usr" "$REL"
cp "$K/arch/arm/boot/zImage" "$T/boot/vmlinuz"
cp "$K/arch/arm/boot/dts/mediatek/mt6582-jlinksz-zh960.dtb" "$T/boot/dtbs/mediatek/"
cp "$K/include/config/kernel.release" "$T/usr/share/kernel/nura-mediatek-mt6582/"
cp "$K/.config" "$D/config-nura-mediatek-mt6582.armv7"
tar czf "$D/linux-nura-mediatek-mt6582-$REL.tar.gz" --owner=0 --group=0 --numeric-owner -C "$T" boot usr
echo "$REL" > "$D/kernel.version"
ls -la "$D"
