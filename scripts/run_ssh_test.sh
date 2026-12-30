#!/bin/bash
source "$(dirname "$(readlink -f "$0")")/adb_guard.sh"
# Прошить ~/build/zh960/out/test_boot.img в recovery, загрузить Linux и выполнить команды на планшете по ssh (через IPv6 link-local на usb0).
# Если планшет сейчас в Linux (ssh отвечает) — сначала перезагружает его в Android. Результат команд — в stdout.
cd "$(dirname "$0")/.."
SH6=${SH6:-$PWD/scripts/sh6.sh}
if $SH6 true 2>/dev/null; then $SH6 'sync; reboot' >/dev/null 2>&1; sleep 15; fi
for i in $(seq 1 100); do [ "$(timeout 10 adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ] && break; sleep 3; done
python3 -I scripts/flash_chunked.py ~/build/zh960/out/test_boot.img /dev/block/mmcblk0 0x2d80000 --yes 2>&1 | tail -1 | grep -q "RESULT: OK" || { echo "FLASH FAILED"; exit 1; }
adb reboot recovery
echo "жду Linux (до 300 с)..."
for i in $(seq 1 100); do sleep 3; $SH6 true 2>/dev/null && break; done
$SH6 true 2>/dev/null || { echo "Linux по ssh не ответил"; exit 2; }
for c in "$@"; do echo "\$ $c"; $SH6 "$c"; done
