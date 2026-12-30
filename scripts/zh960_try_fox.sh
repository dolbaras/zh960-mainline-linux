#!/bin/bash
# Запуск OrangeFox из Nura со сторожем связи: заливает ramdisk Fox (по умолчанию из сборки), ставит fox_mode + android_watch и перезагружает.
# Если связь с ПК пропадёт на 5 минут (или Fox не создаст android_ok за 15 минут), планшет сам вернётся в Nura.
# usage: scripts/zh960_try_fox.sh [ramdisk-recovery.img]
SRC=$(cd "$(dirname "$0")/.." && pwd)
R=${1:-$HOME/build/zh960/fox/12.1/out/target/product/zh960/ramdisk-recovery.img}
"$SRC/scripts/sh6.sh" 'mkdir -p /data/linux/fox; cat > /data/linux/fox/ramdisk.img.new && mv /data/linux/fox/ramdisk.img.new /data/linux/fox/ramdisk.img; sync; rm -f /data/linux/android_failed /data/linux/android_alive; touch /data/linux/fox_mode /data/linux/android_watch; sync; reboot' < "$R" || exit 1
sleep 50
for i in $(seq 1 40); do
	command adb devices 2>/dev/null | grep -q "0123456789ABCDEF.*recovery" && { echo "Fox на связи (adb -s 0123456789ABCDEF)"; exit 0; }
	sleep 6
done
echo "Fox по adb не появился (сторож вернёт планшет в Nura через ~5-15 минут)"; exit 1
