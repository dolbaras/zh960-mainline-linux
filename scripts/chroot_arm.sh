#!/bin/bash
# Запуск команды внутри ARM-rootfs на ПК без root: user namespace + chroot + qemu-user (binfmt). usage: chroot.sh 'команда'
R=~/build/zh960/rootfs
cp -n /usr/bin/qemu-arm-static $R/usr/bin/   # нужен только на ПК, на планшет не пушить
exec unshare -Ur --mount sh -c "mount -t proc proc $R/proc 2>/dev/null; mount --rbind /dev $R/dev 2>/dev/null; chroot $R /usr/bin/qemu-arm-static /bin/sh -c 'export PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root; $1'"
