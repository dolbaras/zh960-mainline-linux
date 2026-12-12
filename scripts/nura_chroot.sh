#!/bin/bash
# Команда внутри ARM-rootfs Nura на ПК без root (user namespace + chroot + qemu-user). usage: nura_chroot.sh 'команда'
R=${NURA_ROOT:-$HOME/build/zh960/nura/rootfs}
cp -n /usr/bin/qemu-arm-static $R/usr/bin/
cp /etc/resolv.conf $R/etc/resolv.conf 2>/dev/null
exec unshare -Ur --mount sh -c "mount -t proc proc $R/proc 2>/dev/null; mount --rbind /dev $R/dev 2>/dev/null; chroot $R /usr/bin/qemu-arm-static /bin/sh -c 'export PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root; $1'"
