#!/bin/bash
# Сборка незавершённых модулей (kernel/files/wip) вне дерева ядра ~/build/zh960/linux -> ~/build/zh960/extmod.
# Дерево должно соответствовать загруженному ядру (то же, из которого собран образ), иначе insmod откажет по vermagic/CRC.
set -euo pipefail
P=$(cd "$(dirname "$0")/.." && pwd); E=$HOME/build/zh960/extmod
rm -rf "$E"; mkdir -p "$E"; cp "$P"/kernel/files/wip/*.c "$P"/kernel/files/wip/*.h "$E/" 2>/dev/null || cp "$P"/kernel/files/wip/*.c "$E/"
# X.c + X-neon.c собираются в один модуль X.ko (NEON-часть — со своими флагами)
( cd "$E"; for f in *.c; do
	n=${f%.c}
	case $n in *-neon|*-core) continue;; esac
	echo "obj-m += $n.o"
	if [ -f "$n-neon.c" ]; then
		mv "$n.c" "$n-core.c"
		echo "$n-y := $n-core.o $n-neon.o"
		echo "CFLAGS_$n-neon.o += \$(CC_FLAGS_FPU) -O3 -funroll-loops -mtune=cortex-a7"
		echo "CFLAGS_REMOVE_$n-neon.o += \$(CC_FLAGS_NO_FPU)"
	fi
done ) > "$E/Kbuild"
make -C "$HOME/build/zh960/linux" ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- M="$E" modules 2>&1 | grep -E "warning|error" || true
ls -l "$E"/*.ko
