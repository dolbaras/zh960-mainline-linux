#!/bin/bash
# Сборка модуля модема (modem/) под ядро ~/build/zh960/linux. Путь проекта с пробелом -> копия в ~/build/zh960/modem-build.
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
B=$HOME/build/zh960; W=$B/modem-build
mkdir -p "$W"
rsync -a --delete "$P/modem/" "$W/"
make -C "$B/linux" M="$W" ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- -j"$(nproc)" -k modules </dev/null
