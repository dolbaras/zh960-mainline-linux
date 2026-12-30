#!/bin/bash
source "$(dirname "$(readlink -f "$0")")/adb_guard.sh"
# Прошить test_boot.img в recovery, перезагрузить планшет, дождаться USB-сети (usb0 гаджета, DHCP от планшета)
# и выполнить на планшете команды из аргументов через telnet (10.55.0.2). Планшет остаётся в Linux до окончания HOLD_SECONDS.
cd "$(dirname "$0")/.."
for i in $(seq 1 60); do [ "$(adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ] && break; sleep 3; done
python3 -I scripts/flash_chunked.py ~/build/zh960/out/test_boot.img /dev/block/mmcblk0 0x2d80000 --yes 2>&1 | tail -1 | grep -q "RESULT: OK" || { echo "FLASH FAILED"; exit 1; }
adb reboot recovery
echo "жду появления USB-сети (до 240 с)..."
for i in $(seq 1 120); do
  if ip -4 -br addr | grep -q "10\.55\.0\."; then break; fi
  sleep 2
done
ip -br addr | grep -E "10\.55|usb|enx" 
(sleep 2; for c in "$@"; do echo "$c"; sleep 1; done; sleep 2) | nc -w 15 10.55.0.2 23 | tr -d '\r' | strings
