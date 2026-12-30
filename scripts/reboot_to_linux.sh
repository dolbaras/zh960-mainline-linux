#!/bin/bash
source "$(dirname "$(readlink -f "$0")")/adb_guard.sh"
# Перезагрузка планшета обратно в Linux без прошивки: reboot (OpenRC) → Android → adb reboot recovery → ssh.
# usage: reboot_to_linux.sh [команды для выполнения после загрузки...]   (те же, что у flash_from_linux.sh)
cd "$(dirname "$0")/.."
SH="$PWD/scripts/sh6.sh"
T0=$(date +%s)
timeout 20 "$SH" 'sync; reboot' >/dev/null 2>&1
for i in $(seq 1 90); do adb devices | grep -q "device$" && break; sleep 4; done
for i in $(seq 1 60); do [ "$(timeout 10 adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ] && break; sleep 3; done
sleep 5; adb reboot recovery; T1=$(date +%s)
for i in $(seq 1 90); do sleep 2; ping -c1 -W1 10.55.0.2 >/dev/null 2>&1 && break; done
for i in $(seq 1 30); do sleep 2; "$SH" true 2>/dev/null && break; done
"$SH" true 2>/dev/null || { echo "ssh не отвечает"; exit 3; }
echo "Linux доступен по ssh через $(( $(date +%s) - T1 )) с после adb reboot recovery (весь цикл $(( $(date +%s) - T0 )) с)"
for c in "$@"; do echo "\$ $c"; "$SH" "$c"; done
