#!/bin/bash
# ОПЦИОНАЛЬНО (запускает пользователь): сделать «хаб» загрузкой по умолчанию — записать гибридный образ в слот boot.
# Гибрид = стоковое ядро + ramdisk Lineage; по умолчанию стартует Alpine/HA, а если есть флаг /data/linux/android_mode — обычный Android.
# Откат: scripts/restore_stock_boot.sh. Стоковый TWRP — scripts/restore_stock_recovery.sh.
set -e
cd "$(dirname "$0")/.."
scripts/build_hub_boot.sh ROOTFS
python3 -I scripts/flash_chunked.py ~/build/zh960/out/hub_boot.img /dev/block/mmcblk0 0x1e80000 --yes
echo "Готово. Перезагрузите: adb reboot"
