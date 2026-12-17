#!/bin/sh
# Запуск стокового GPS-движка (Android mnld + libmnl.so) в chroot /root/andr на планшете (запускать НА планшете).
# Фирменные файлы (system/{lib,xbin}) в репозиторий не входят: берутся из стокового образа (см. docs/STATUS.md, ловушка 50).
R=/root/andr
modprobe mtk_stp_gps_soc 2>/dev/null
MAJ=$(awk '$2=="mtk_stp_GPS_chrdev"{print $1}' /proc/devices)
mountpoint -q $R/dev || mount -t tmpfs tmpfs $R/dev
mountpoint -q $R/proc || mount -t proc proc $R/proc
mkdir -p $R/dev/log $R/data/gps_mnl $R/data/misc/gps $R/data/agps_supl $R/data/nvram $R/sc
for n in null:1:3 zero:1:5 random:1:8 urandom:1:9 tty:5:0; do
	f=${n%%:*}; r=${n#*:}; [ -e $R/dev/$f ] || mknod -m 666 $R/dev/$f c ${r%%:*} ${r##*:}
done
[ -e $R/dev/stpgps ] || mknod -m 666 $R/dev/stpgps c "$MAJ" 0
for l in main system radio events; do [ -e $R/dev/log/$l ] || : ; done
mkdir -p $R/dev/pts; mountpoint -q $R/dev/pts || mount --bind /dev/pts $R/dev/pts
mountpoint -q $R/sys || mount -t tmpfs tmpfs $R/sys
mkdir -p $R/sys/class/gpsdrv/gps
for f in status pwrctl suspend state pwrsave; do [ -e $R/sys/class/gpsdrv/gps/$f ] || echo 0 > $R/sys/class/gpsdrv/gps/$f; done
export ANDROID_ROOT=/system ANDROID_DATA=/data
export LD_PRELOAD="/system/lib/libxlog.so:/system/lib/libzh960stub.so"
exec chroot $R /system/xbin/mnld
