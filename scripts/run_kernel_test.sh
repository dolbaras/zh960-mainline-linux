#!/bin/bash
source "$(dirname "$(readlink -f "$0")")/adb_guard.sh"
# Прошить ~/build/zh960/out/test_boot.img в recovery, перезагрузиться, дождаться Android, напечатать время жизни и reboot-reason.
cd "$(dirname "$0")/.."
for i in $(seq 1 60); do [ "$(adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ] && break; sleep 3; done
python3 -I scripts/flash_chunked.py ~/build/zh960/out/test_boot.img /dev/block/mmcblk0 0x2d80000 --yes 2>&1 | tail -1 | grep -q "RESULT: OK" || { echo "FLASH FAILED"; exit 1; }
T0=$(date +%s); adb reboot recovery; sleep 20
while true; do v=$(timeout 10 adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r'); [ "$v" = 1 ] && break; [ $(( $(date +%s) - T0 )) -gt 480 ] && { echo "TIMEOUT: планшет не вернулся (нужна ручная перезагрузка)"; exit 2; }; sleep 3; done
E=$(( $(date +%s) - T0 )); UP=$(adb shell cut -d. -f1 /proc/uptime | tr -d '\r')
echo "всего $E с; Linux жил ≈ $(( E - UP - 15 )) с"
adb shell 'grep -E "WDT status|CORE_" /proc/aed/reboot-reason'
