#!/bin/busybox sh
# Запускается из init (PID 1) в режиме ROOTFS_BOOT: монтирует /data (userdata Android) через loop со смещением
# и переключается на Alpine в /data/linux/rootfs. При неудаче — запасной вариант: отладочная оболочка net.sh.
# Смещение: физический адрес eMMC в Linux = Android-адрес + 0xb80000; usrdata = 0x59080000 -> 0x59c00000.
/bin/busybox --install -s /bin
export PATH=/bin
log() { echo "boot.sh: $*" > /dev/kmsg; }
i=0; while [ ! -b /dev/mmcblk0 ] && [ $i -lt 30 ]; do sleep 1; i=$((i+1)); done
mkdir -p /data /newroot
if losetup -o $((0x59c00000)) /dev/loop0 /dev/mmcblk0 && mount -t ext4 -o rw,noatime /dev/loop0 /data; then
	ROOT=/data/linux/rootfs
	# режим Nura (postmarketOS): флаг-файл /data/linux/nura_mode и rootfs в /data/linux/nura
	[ -e /data/linux/nura_mode ] && [ -x /data/linux/nura/sbin/init ] && ROOT=/data/linux/nura
	if [ -x $ROOT/sbin/init ]; then
		mount --bind $ROOT /newroot
		mkdir -p /newroot/data /newroot/proc /newroot/sys /newroot/dev
		mount --move /dev /newroot/dev; mount --move /proc /newroot/proc; mount --move /sys /newroot/sys
		mount --bind /data /newroot/data
		log "switch_root -> $ROOT"
		exec switch_root /newroot /sbin/init
	fi
	log "нет /data/linux/rootfs/sbin/init"
else
	log "не удалось смонтировать userdata"
fi
exec /bin/busybox sh /etc/net.sh
