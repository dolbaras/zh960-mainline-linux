#!/bin/bash
# Собирает установочный пакет для recovery ZH960 (tar): образы Android 9 (pe|los) и/или образ ядра/recovery.
#   scripts/zh960_pack.sh [pe|los] [--kernel [образ]] [--linux rootfs.tar.gz] [--fox ramdisk.img] [--wipe] [-o файл.tar]
#   scripts/zh960_pack.sh --kernel-only [образ] [-o файл.tar]
# В пакете (любые части — установка независимая, разметка docs/LAYOUT.md): android/{system,vendor,ramdisk}.img (+flavor, WIPE), linux/nura.tar.gz,
# fox/ramdisk.img, recovery-slot.img, VERSION, MD5SUMS. Данные Android (раздел adata) recovery сохраняет, если прошивка (flavor) та же.
# Установка: scripts/zh960_recovery_install.sh файл.tar (планшет в recovery) или на SD-карту (FAT32) как zh960-*.tar.
set -eu
SRC=$(cd "$(dirname "$0")/.." && pwd)
FL=; KERN=; OUT=; LIN=; FOX=; WIPE=
while [ $# -gt 0 ]; do
	case $1 in
	pe|los) FL=$1 ;;
	--kernel) KERN=$HOME/build/zh960/out/test_boot.img; [ $# -gt 1 ] && [ -f "$2" ] && { KERN=$2; shift; } ;;
	--kernel-only) KERN=$HOME/build/zh960/out/test_boot.img; [ $# -gt 1 ] && [ -f "$2" ] && { KERN=$2; shift; } ;;
	--linux) LIN=$2; shift ;;
	--fox) FOX=$2; shift ;;
	--wipe) WIPE=1 ;;
	-o) OUT=$2; shift ;;
	*) echo "неизвестный аргумент $1"; exit 1 ;;
	esac; shift
done
[ -n "$FL" ] || [ -n "$KERN" ] || [ -n "$LIN" ] || [ -n "$FOX" ] || { sed -n 2,8p "$0"; exit 1; }
T=$(mktemp -d /tmp/claude-1000/zh960pack.XXXXXX); trap 'rm -rf "$T"' EXIT
V="zh960 $(date +%F) ${FL:-parts}"
if [ -n "$FL" ]; then
	O=$HOME/build/zh960/a9/$FL/out/target/product/zh960
	D=android
	mkdir -p "$T/$D"
	for f in system vendor; do
		if file "$O/$f.img" | grep -q "Android sparse"; then "$HOME/build/zh960/a9/$FL/out/host/linux-x86/bin/simg2img" "$O/$f.img" "$T/$D/$f.img"; else cp "$O/$f.img" "$T/$D/$f.img"; fi
	done
	cp "$O/ramdisk.img" "$T/$D/ramdisk.img"; echo "$FL" > "$T/$D/flavor"; [ -n "$WIPE" ] && : > "$T/$D/WIPE"
	V="$V $(strings "$T/$D/vendor.img" | grep -m1 -o 'builder[0-9]*' || true)"
fi
if [ -n "$LIN" ]; then mkdir -p "$T/linux"; cp "$LIN" "$T/linux/nura.tar.gz"; V="$V linux"; fi
if [ -n "$FOX" ]; then mkdir -p "$T/fox"; cp "$FOX" "$T/fox/ramdisk.img"; V="$V fox"; fi
if [ -n "$KERN" ]; then
	[ "$(stat -c %s "$KERN")" -le 15728640 ] || { echo "образ ядра больше 15 728 640 Б"; exit 1; }
	cp "$KERN" "$T/recovery-slot.img"
fi
echo "$V" > "$T/VERSION"
( cd "$T" && find . -type f ! -name MD5SUMS | sed 's|^\./||' | sort | xargs md5sum > MD5SUMS )
[ -n "$OUT" ] || OUT=$HOME/build/zh960/pkg/zh960-${FL:-kernel}-$(date +%Y%m%d-%H%M).tar
mkdir -p "$(dirname "$OUT")"
( cd "$T" && tar cf "$OUT" --owner=0 --group=0 . )
ls -la "$OUT"; echo "VERSION: $V"
