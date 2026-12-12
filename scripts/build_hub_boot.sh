#!/bin/bash
# Образ «хаб»: стоковое ядро Android 3.4.67 + ramdisk Lineage с подменой zygote на chroot Alpine (hubmode/init.zh960.rc).
# usage: build_hub_boot.sh [RECOVERY|ROOTFS]   -> ~/build/zh960/out/hub_boot.img (по умолчанию имя RECOVERY — для слота recovery)
set -euo pipefail
P="$(cd "$(dirname "$0")/.." && pwd)"; B=~/build/zh960; S=$B/stockboot; OUT=$B/out; NAME=${1:-RECOVERY}
[ -f "$S/kernel.mtk" ] || python3 -I "$P/scripts/unpack_bootimg.py" "$P/backup/parts/bootimg.img" "$S"
rm -rf "$S/rd2"; mkdir -p "$S/rd2"; (cd "$S/rd2" && gzip -dc ../ramdisk.cpio.gz | cpio -id --quiet --no-absolute-filenames 2>/dev/null)
# import /init.${ro.zygote}.rc по какой-то причине не подхватывает новый файл — дописываем наши блоки прямо в init.mt6582.rc,
# а zygote делаем disabled
cat "$P/hubmode/init.zh960.rc" >> "$S/rd2/init.mt6582.rc"
# zygote остаётся определён, но disabled: в режиме Android его запускает zh960-start.sh (флаг /data/linux/android_mode)
sed -i 's/^    class main$/    class main\n    disabled/' "$S/rd2/init.zygote32.rc"
(cd "$S/rd2" && find . | cpio -o -H newc --quiet --owner=0:0 | gzip -9 > "$OUT/hub_ramdisk.cpio.gz")
python3 -I "$P/scripts/mtk_wrap.py" "$OUT/hub_ramdisk.cpio.gz" "$OUT/hub_ramdisk.mtk" "$NAME"
python3 -I "$P/scripts/pack_bootimg.py" "$S/kernel.mtk" "$OUT/hub_ramdisk.mtk" "$OUT/hub_boot.img" 0x10008000 0x11000000 0x10f00000 0x10000100
ls -la "$OUT/hub_boot.img"
