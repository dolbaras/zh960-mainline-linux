#!/bin/bash
# Вернуть стоковый TWRP в слот recovery из бэкапа (слот перестанет запускать Linux).
cd "$(dirname "$0")/.."
python3 -I scripts/flash_chunked.py backup/parts/recovery.img /dev/block/mmcblk0 0x2d80000 --yes
