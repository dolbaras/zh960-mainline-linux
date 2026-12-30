#!/bin/bash
# Достаёт из стокового образа system файлы GPS-движка (mnld + его библиотеки) и собирает заглушку.
# Использование: zh960_gps_files.sh <каталог назначения>   → <каталог>/system/{bin,lib,xbin}
# Файлы фирменные: в репозиторий и пакеты не входят.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
IMG=${ZH960_STOCK_SYSTEM:-$HERE/backup/parts/android.img}
OUT=$(mkdir -p "$1" && cd "$1" && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT/system/bin" "$OUT/system/lib" "$OUT/system/xbin"
debugfs -R "rdump /lib $TMP" "$IMG" >/dev/null 2>&1
debugfs -R "dump /xbin/mnld $OUT/system/xbin/mnld" "$IMG" >/dev/null 2>&1
debugfs -R "dump /bin/linker $OUT/system/bin/linker" "$IMG" >/dev/null 2>&1
chmod 755 "$OUT/system/xbin/mnld" "$OUT/system/bin/linker"
# замыкание зависимостей mnld
todo="$OUT/system/xbin/mnld $TMP/lib/libxlog.so"	# libxlog подгружается через LD_PRELOAD
need="libxlog.so"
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
echo "файлы GPS-движка: $OUT/system"
