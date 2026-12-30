#!/system/bin/sh
# Службы, общие с Linux: тот же демон из rootfs Nura (/hostdata) запускается под Android.
# Аргументы: <модуль ядра из extra/> <демон в /usr/bin> [ждать: не монтировать самим, дождаться первого экземпляра]
N=/hostdata/linux/nura
MOD=$1
DAEMON=$2
[ -e $N/usr/bin/$DAEMON ] || { log -t zh960 "нет $N/usr/bin/$DAEMON"; exit 0; }
insmod $N/lib/modules/*/extra/$MOD.ko 2>/dev/null
if [ "$3" = wait ]; then
	i=0
	while ! grep -q " $N/run " /proc/mounts && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
fi
grep -q " $N/proc " /proc/mounts || mount -t proc proc $N/proc
grep -q " $N/sys " /proc/mounts || mount -t sysfs sysfs $N/sys
grep -q " $N/dev " /proc/mounts || { mount -o bind /dev $N/dev; mount -o bind /dev/pts $N/dev/pts; }
grep -q " $N/run " /proc/mounts || mount -t tmpfs tmpfs $N/run
exec chroot $N /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin /usr/bin/python3 /usr/bin/$DAEMON
