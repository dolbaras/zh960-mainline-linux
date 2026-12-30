#!/bin/bash
source "$(dirname "$(readlink -f "$0")")/adb_guard.sh"
# Надёжный дамп всего eMMC MT6582: cat вместо toolbox-dd, сверка MD5 устройства и хоста.
# ВАЖНО: toolbox dd теряет байты при записи в pipe adb — не использовать его для дампа.
set -u
OUT="${1:?usage: dump_emmc.sh <outdir>}"
mkdir -p "$OUT"; cd "$OUT"
DEV=/dev/block/mmcblk0
echo "[$(date +%T)] md5 on device..."
adb shell "md5sum $DEV" | awk '{print $1}' > device.md5
echo "[$(date +%T)] device md5: $(cat device.md5)"
echo "[$(date +%T)] streaming with cat..."
adb exec-out "cat $DEV" | tee mmcblk0.img | md5sum | awk '{print $1}' > host.md5
echo "[$(date +%T)] host md5:   $(cat host.md5)"
echo "size: $(stat -c %s mmcblk0.img) (expected 15723921408)"
if [ "$(cat device.md5)" = "$(cat host.md5)" ] && [ "$(stat -c %s mmcblk0.img)" = 15723921408 ]; then
  echo "RESULT: OK"; sha256sum mmcblk0.img > mmcblk0.img.sha256
else
  echo "RESULT: MISMATCH"
fi
