#!/bin/bash
# Сборка пакетов Nura (device/kernel/connsys) внутри ARM-chroot ~/build/zh960/nura/rootfs. Результат: ~/build/zh960/nura/rootfs/root/packages/nura/armv7
# Предварительно: scripts/nura_pack_kernel.sh. usage: nura_build_pkgs.sh [пакеты...]  (по умолчанию все три)
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
R=$HOME/build/zh960/nura/rootfs; D=$HOME/build/zh960/nura/dist
PKGS=${@:-"linux-nura-mediatek-mt6582 zh960-connsys device-jlinksz-zh960"}
mkdir -p $R/build/nura
for p in $PKGS; do rm -rf $R/build/nura/$p; cp -r "$P/nura/aports/$p" "$R/build/nura/$p"; done
# распаковку делаем на хосте (tar под qemu-user не умеет chmod)
if [ -d "$R/build/nura/linux-nura-mediatek-mt6582" ]; then mkdir -p "$R/build/nura/linux-nura-mediatek-mt6582/stage"; tar xzf "$D"/linux-nura-mediatek-mt6582-*.tar.gz -C "$R/build/nura/linux-nura-mediatek-mt6582/stage"; fi
if [ -d "$R/build/nura/zh960-connsys" ]; then cp "$D"/src/mtk_stp_launcher "$D"/src/stpbt-vhci-bridge "$R/build/nura/zh960-connsys/"; mkdir -p "$R/build/nura/zh960-connsys/stage"; tar xzf "$D/src/firmware.tar.gz" -C "$R/build/nura/zh960-connsys/stage"; fi
for p in $PKGS; do
	echo "=== $p ==="
	"$P/scripts/nura_chroot.sh" "export PACKAGER=zh960; ls /root/.config/abuild/*.rsa >/dev/null 2>&1 || abuild-keygen -a -n >/dev/null 2>&1; cp /root/.config/abuild/*.pub /etc/apk/keys/; cd /build/nura/$p && abuild -F checksum && abuild -F -d 2>&1 | tail -25"
done
