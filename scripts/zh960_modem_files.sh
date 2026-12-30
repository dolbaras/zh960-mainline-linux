#!/bin/bash
# Достаёт из стоковых образов всё для файлового сервера модема (ccci_fsd) и его NVRAM.
# usage: zh960_modem_files.sh <каталог>  → <каталог>/{system/{bin,lib,xbin,etc/firmware},data/nvram,protect_f,protect_s}
# Файлы фирменные, а в NVRAM лежат IMEI и калибровки: в репозиторий и пакеты не входят.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
PARTS=$HERE/backup/parts
IMG=${ZH960_STOCK_SYSTEM:-$PARTS/android.img}
OUT=$(mkdir -p "$1" && cd "$1" && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT/system/bin" "$OUT/system/lib" "$OUT/system/xbin" "$OUT/system/etc/firmware" "$OUT/data" "$OUT/protect_f" "$OUT/protect_s"
debugfs -R "rdump /lib $TMP" "$IMG" >/dev/null 2>&1
debugfs -R "dump /bin/ccci_fsd $OUT/system/xbin/ccci_fsd" "$IMG" >/dev/null 2>&1
debugfs -R "dump /bin/linker $OUT/system/bin/linker" "$IMG" >/dev/null 2>&1
for f in modem_1_wg_n.img catcher_filter_1_wg_n.bin; do debugfs -R "dump /etc/firmware/$f $OUT/system/etc/firmware/$f" "$IMG" >/dev/null 2>&1; done
chmod 755 "$OUT/system/xbin/ccci_fsd" "$OUT/system/bin/linker"
# замыкание зависимостей
todo="$OUT/system/xbin/ccci_fsd"; need=""
while [ -n "$todo" ]; do
	next=
	for f in $todo; do
		for n in $(readelf -d "$f" | sed -n 's/.*(NEEDED).*\[\(.*\)\].*/\1/p'); do
			case " $need " in *" $n "*) continue ;; esac
			need="$need $n"
			next="$next $TMP/lib/$n"
		done
	done
	todo=$next
done
for n in $need; do cp "$TMP/lib/$n" "$OUT/system/lib/$n"; done
arm-linux-gnueabihf-gcc -shared -fPIC -nostdlib -fno-builtin -O2 -o "$OUT/system/lib/libzh960stub.so" "$HERE/scripts/zh960_gps_stub.c"
# NVRAM модема (из резервной копии /data/nvram) и разделы protect_f/protect_s
tar -C "$OUT/data" -xf "$HERE/backup/android-nvram-20261209.tar" nvram
debugfs -R "rdump /md $OUT/protect_f" "$PARTS/protect_f.img" >/dev/null 2>&1
debugfs -R "rdump /md $OUT/protect_s" "$PARTS/protect_s.img" >/dev/null 2>&1
echo "готово: $OUT (библиотеки:$need)"
