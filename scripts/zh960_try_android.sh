#!/bin/bash
# Одноразовый запуск Android из Nura со сторожем: если связь с ПК/роутером пропадёт на 5 минут или Android не загрузится за 15 минут,
# планшет сам вернётся в Nura (init.c: android_watch/android_alive/android_guard). Ждёт boot_completed и подключает adb по сети.
source "$(dirname "$0")/adb_guard.sh" 2>/dev/null
SRC=$(cd "$(dirname "$0")/.." && pwd)
"$SRC/scripts/sh6.sh" 'rm -f /data/linux/android_failed /data/linux/android_alive; touch /data/linux/android_mode /data/linux/android_watch; sync; reboot' || exit 1
sleep 60
for i in $(seq 1 30); do ping -c1 -W2 10.55.0.2 >/dev/null 2>&1 && break; sleep 10; done
adb connect 10.55.0.2:5555 >/dev/null 2>&1
for i in $(seq 1 40); do
	v=$(adb -s 10.55.0.2:5555 shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')
	[ "$v" = 1 ] && { echo "Android загружен"; exit 0; }
	sleep 8
done
echo "Android не загрузился (сторож вернёт планшет в Nura)"; exit 1
