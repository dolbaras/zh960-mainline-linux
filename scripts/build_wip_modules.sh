#!/bin/bash
# Сборка незавершённых модулей (kernel/files/wip) вне дерева ядра ~/build/zh960/linux -> ~/build/zh960/extmod.
# Дерево должно соответствовать загруженному ядру (то же, из которого собран образ), иначе insmod откажет по vermagic/CRC.
set -euo pipefail
P=$(cd "$(dirname "$0")/.." && pwd); E=$HOME/build/zh960/extmod
rm -rf "$E"; mkdir -p "$E"; cp "$P"/kernel/files/wip/*.c "$E/"
( cd "$P/kernel/files/wip"; for f in *.c; do echo "obj-m += ${f%.c}.o"; done ) > "$E/Kbuild"
make -C "$HOME/build/zh960/linux" ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- M="$E" modules 2>&1 | grep -E "warning|error" || true
ls -l "$E"/*.ko
