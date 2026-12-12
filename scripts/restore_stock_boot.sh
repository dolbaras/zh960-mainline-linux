#!/bin/bash
# Вернуть стоковый boot (Lineage) из бэкапа.
cd "$(dirname "$0")/.."
python3 -I scripts/flash_chunked.py backup/parts/bootimg.img /dev/block/mmcblk0 0x1e80000 --yes
