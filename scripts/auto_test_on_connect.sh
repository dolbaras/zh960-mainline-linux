#!/bin/bash
source "$(dirname "$(readlink -f "$0")")/adb_guard.sh"
# Ждёт планшет в Android (adb), проверяет заряд (>= MINBAT %, по умолчанию 20), затем прошивает test_boot.img в recovery-слот,
# грузит Linux и собирает диагностику (GPU, зарядка, датчики, подсветка). Лог: logs/auto_test.log
cd "$(dirname "$0")/.."; mkdir -p logs
MINBAT=${MINBAT:-20}
for i in $(seq 1 1200); do adb devices 2>/dev/null | grep -q "device$" && break; sleep 5; done
for i in $(seq 1 100); do [ "$(timeout 10 adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ] && break; sleep 3; done
LVL=$(adb shell dumpsys battery 2>/dev/null | tr -d '\r' | awk '/level:/{print $2}')
echo "уровень батареи: ${LVL:-?}%"
[ "${LVL:-0}" -ge "$MINBAT" ] || { echo "заряд ниже $MINBAT% — прошивку не начинаю (Linux пока не умеет надёжно заряжать)"; exit 3; }
scripts/run_ssh_test.sh \
 'uname -r; dmesg | grep -iE "mfg|lima|mali|BLS|charger|da311|i2c2|mt6323" | head -40' \
 'ls -l /dev/dri /sys/class/backlight /sys/class/power_supply /sys/bus/iio/devices 2>&1' \
 'for f in /sys/class/power_supply/*/; do echo $f; for a in status voltage_now current_now capacity online; do [ -r $f$a ] && echo "  $a=$(cat $f$a)"; done; done' \
 'for d in /sys/bus/iio/devices/iio:device*; do echo $d $(cat $d/name); cat $d/in_accel_x_raw $d/in_accel_y_raw $d/in_accel_z_raw 2>&1; done' \
 'busybox devmem 0x1400a0a0 32; busybox devmem 0x1400a000 32' 2>&1 | tee logs/auto_test.log
