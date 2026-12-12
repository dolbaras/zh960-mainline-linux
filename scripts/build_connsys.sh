#!/bin/bash
# Сборка внешних модулей CONSYS (BTIF/WMT/BT/GPS/Wi-Fi/FM) под ядро ~/build/zh960/linux.
# Путь проекта содержит пробел -> kbuild не справляется, собираем в ~/build/zh960/connsys-build.
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
B=$HOME/build/zh960; K=$B/linux; W=$B/connsys-build
mkdir -p "$W"
rsync -a --delete --exclude=tools --exclude=README.md "$P/connsys/" "$W/"
make -C "$W" KDIR="$K" EXTRA_SYMS= -j"$(nproc)" </dev/null
find "$W" -name '*.ko' -exec ls -la {} \;
