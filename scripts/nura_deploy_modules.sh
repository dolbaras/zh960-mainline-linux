#!/bin/bash
# ПОСЛЕ ЛЮБОЙ пересборки ядра/смены .config: пересобрать модули (in-tree + connsys) из ТОГО ЖЕ дерева и развернуть в rootfs
# работающего Nura (ssh 10.55.0.2). Модули от другой конфигурации ядра падают в oops (bt_sock_alloc, mtk_wmt_probe) и
# вешают CPU с отключёнными IRQ -> сброс WDT (случай 2026-12-07). Порядок: build_test_boot.sh -> этот скрипт -> flash_from_linux.sh.
set -euo pipefail
P=$(cd "$(dirname "$0")/.." && pwd)
B=$HOME/build/zh960; K=$B/linux; D=$B/nura/dist; S=${TMPDIR:-/tmp}
make -C "$K" ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- modules -j"$(nproc)" >/dev/null
"$P/scripts/build_connsys.sh" >/dev/null
"$P/scripts/nura_pack_kernel.sh" >/dev/null
REL=$(cat "$D/kernel.version")
# внешние модули (не в дереве ядра): камера V4L2 (kernel/files/wip/zh960-camera.c) -> .../extra, после depmod грузится по modules-load.d
"$P/scripts/build_wip_modules.sh" >/dev/null
mkdir -p "$D/pkg/usr/lib/modules/$REL/extra"
cp "$B/extmod/zh960-camera.ko" "$D/pkg/usr/lib/modules/$REL/extra/"
# модем (modem/) — тоже внешний модуль; wwan.ko приходит из самого дерева
"$P/scripts/build_modem.sh" >/dev/null
cp "$B/modem-build/zh960_ccci.ko" "$D/pkg/usr/lib/modules/$REL/extra/"
tar czf "$S/mods.tgz" --owner=0 --group=0 -C "$D/pkg/usr/lib/modules" "$REL"
M=$(md5sum "$S/mods.tgz" | cut -d' ' -f1)
"$P/scripts/sh6.sh" 'cat > /tmp/mods.tgz' < "$S/mods.tgz"
R=$("$P/scripts/sh6.sh" 'md5sum /tmp/mods.tgz' | cut -d' ' -f1)
[ "$R" = "$M" ] || { echo "md5 не совпал: $R != $M"; exit 2; }
"$P/scripts/sh6.sh" "set -e; cd /usr/lib/modules; mkdir -p /root/modules-old; [ -d $REL ] && mv $REL /root/modules-old/$REL.\$(date +%s); tar xzf /tmp/mods.tgz -C /usr/lib/modules; depmod -a $REL; test -f $REL/modules.dep; ls -1 /root/modules-old | sort | head -n -2 | sed \"s|^|/root/modules-old/|\" | xargs -r rm -rf; sync"
echo "модули $REL развёрнуты (md5 $M). Теперь образ: scripts/flash_from_linux.sh (он же перезагрузит планшет)."
