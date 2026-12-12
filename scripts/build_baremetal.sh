#!/bin/bash
# Сборка bare-metal образа (вместо ядра) в формате MTK LK. usage: build_baremetal.sh NAME   (исходник tools/baremetal/NAME.c)
set -euo pipefail
P="$(cd "$(dirname "$0")/.." && pwd)"; N="${1:-hello_fb}"; OUT=~/build/zh960/out; mkdir -p "$OUT"
CC=arm-linux-gnueabihf-gcc
$CC ${EXTRA_CFLAGS:-} -marm -mcpu=cortex-a7 -O1 -ffreestanding -nostdlib -nostartfiles -fno-pic -fno-stack-protector -static -no-pie -Wl,--build-id=none \
    -T "$P/tools/baremetal/link.ld" -o "$OUT/$N.elf" "$P/tools/baremetal/start.S" "$P/tools/baremetal/$N.c"
arm-linux-gnueabihf-objcopy -O binary "$OUT/$N.elf" "$OUT/$N.bin"
printf '' | cpio -o -H newc --quiet | gzip -9 > "$OUT/empty.cpio.gz"
python3 -I "$P/scripts/mtk_wrap.py" "$OUT/$N.bin" "$OUT/$N.kernel.mtk" KERNEL
python3 -I "$P/scripts/mtk_wrap.py" "$OUT/empty.cpio.gz" "$OUT/empty.ramdisk.mtk" "${RD_NAME:-RECOVERY}"
python3 -I "$P/scripts/pack_bootimg.py" "$OUT/$N.kernel.mtk" "$OUT/empty.ramdisk.mtk" "$OUT/$N.img" 0x10008000 0x14000000 0x10f00000 0x10000100
ls -l "$OUT/$N.bin" "$OUT/$N.img"
