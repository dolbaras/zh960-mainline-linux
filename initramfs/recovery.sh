#!/bin/busybox sh
# Действия аварийного меню recovery (см. recovery.c; полноценное recovery — Fox). Вызов: recovery.sh menu | boot <nura|android|fox> |
# default | install-net | install-sd | wipe-android | format-linux | logs. Код выхода 42 = «выйти из recovery и продолжить загрузку».
# Разметка — docs/LAYOUT.md: p2 linux (/data), p3 system, p4 vendor, p5 cache, p6 adata (Android /data).
# Проверка на ПК без планшета: ZH960_DATA=/tmp/fake-data sh recovery.sh install-file пакет.tar
export PATH=/bin:/usr/bin:/sbin:/usr/sbin:$PATH
DATA=${ZH960_DATA:-/data}
L=$DATA/linux
STAGE=$DATA/.zh960-stage
SLOT_OFF=$((0x3900000))        # recovery-слот в Linux-адресах (там лежит этот образ); см. scripts/flash_from_linux.sh
SLOT_MAX=$((0xf00000))         # 15 728 640 Б — предел образа
PD=${ZH960_PDEV:-/dev/mmcblk0p}   # разделы: ${PD}2 linux, 3 system, 4 vendor, 5 cache, 6 adata (на ПК-тесте — обычные файлы)

mounted() { [ -d $L ]; }
need_data() { mounted || { echo "no /data (userdata not mounted)"; exit 1; }; }

cur_default() { case $(cat $L/boot_default 2>/dev/null) in pe|los|android) echo android;; *) echo nura;; esac; }

menu() {
	T='	'
	printf 'Boot Linux (Nura)%ssh /etc/recovery.sh boot nura\n' "$T"
	printf 'Boot Android%ssh /etc/recovery.sh boot android\n' "$T"
	printf 'Boot Fox recovery%ssh /etc/recovery.sh boot fox\n' "$T"
	printf 'Default OS: %s (tap = next)%ssh /etc/recovery.sh default\n' "$(cur_default)" "$T"
	printf 'Install package (USB net)%ssh /etc/recovery.sh install-net\n' "$T"
	printf 'Install package (SD card)%ssh /etc/recovery.sh install-sd\n' "$T"
	printf 'Wipe Android data%ssh /etc/recovery.sh wipe-android%s!\n' "$T" "$T"
	printf 'Format Linux partition%ssh /etc/recovery.sh format-linux%s!\n' "$T" "$T"
	printf 'Logs / status%ssh /etc/recovery.sh logs\n' "$T"
	printf 'Reboot%s@reboot\n' "$T"
	printf 'Power off%s@poweroff\n' "$T"
}

do_boot() {
	need_data
	rm -f $L/android_mode $L/android_failed $L/fox_mode
	case $1 in
	nura)    : > $L/nura_mode ;;
	android) : > $L/android_mode ;;
	fox)     : > $L/fox_mode ;;
	esac
	sync
	echo "boot: $1"
	exit 42
}

do_default() {
	need_data
	case $(cur_default) in nura) n=android;; *) n=nura;; esac
	if [ $n = nura ]; then rm -f $L/boot_default; else echo $n > $L/boot_default; fi
	rm -f $L/android_failed; sync
	echo "default OS -> $n"
}

# распаковка пакета (tar со станд. входа или из файла) и установка; вызывается как install-file <файл>|install-stdin
#   android/            -> system.img в p3, vendor.img в p4, cache (p5) чистится; ramdisk.img и flavor в /data/android (ramdisk — последним:
#                          прерванная установка не оставляет загружаемый Android). Данные Android (p6) сохраняются, если flavor тот же
#                          (иначе стираются: чужие данные другой прошивки не нужны); файл android/WIPE — стереть всегда
#   linux/nura.tar.gz   -> rootfs Nura в /data/linux/nura (старый переносится в nura.old, затем удаляется)
#   fox/ramdisk.img     -> /data/linux/fox/ramdisk.img
#   overlay-nura/       -> поверх /data/linux/nura (модули ядра, конфиги)
#   recovery-slot.img   -> запись в recovery-слот eMMC (md5 из MD5SUMS обязателен)
#   MD5SUMS             -> проверка всех файлов пакета до замены чего-либо
unpack_stage() {
	need_data
	rm -rf $STAGE; mkdir -p $STAGE
	case $1 in
	-) tar xf - -C $STAGE ;;
	*) tar xf "$1" -C $STAGE ;;
	esac
	[ $? = 0 ] || { echo "ERROR unpacking (transfer interrupted?)"; rm -rf $STAGE; exit 1; }
}

# запись образа в раздел с проверкой размера и сверкой md5 по прочитанному
write_part() {	# <файл> <устройство>
	S=$(stat -c %s "$1")
	if [ -b "$2" ]; then PS=$(( $(cat /sys/class/block/$(basename $2)/size) * 512 )); else PS=$(stat -c %s "$2"); fi
	[ $S -le $PS ] || { echo "$1 ($S) does not fit $2 ($PS)"; return 1; }
	dd if="$1" of="$2" bs=1M conv=fsync,notrunc 2>/dev/null || return 1
	echo 3 > /proc/sys/vm/drop_caches 2>/dev/null
	M=$(md5sum < "$1" | cut -d' ' -f1)
	R=$(head -c $S "$2" | md5sum | cut -d' ' -f1)
	[ "$M" = "$R" ] || { echo "ERROR: verify failed on $2"; return 1; }
}

zero_part() {	# <устройство> [МиБ]
	dd if=/dev/zero of="$1" bs=1M count=${2:-8} conv=fsync,notrunc 2>/dev/null
}

finish_install() {
	cd $STAGE || exit 1
	# пути: только известные верхние каталоги/файлы; никаких «..»
	for e in $(find . -mindepth 1 -maxdepth 1); do
		case ${e#./} in
		android|linux|fox|overlay-nura|recovery-slot.img|MD5SUMS|VERSION) ;;
		*) echo "unknown item in package: ${e#./} - aborted"; rm -rf $STAGE; exit 1 ;;
		esac
	done
	[ -f VERSION ] && echo "package: $(cat VERSION)"
	if [ -f MD5SUMS ]; then
		echo "checking md5..."
		md5sum -c MD5SUMS > /tmp/md5.log 2>&1 || { tail -n 5 /tmp/md5.log; echo "ERROR: checksums do not match, nothing changed"; rm -rf $STAGE; exit 1; }
		echo "md5 OK"
	else
		echo "package has no MD5SUMS - aborted"; rm -rf $STAGE; exit 1
	fi
	if [ -d android ]; then
		[ -f android/system.img ] && [ -f android/vendor.img ] && [ -f android/ramdisk.img ] || { echo "android: incomplete image set"; rm -rf $STAGE; exit 1; }
		NEWFL=$(cat android/flavor 2>/dev/null || echo android)
		OLDFL=$(cat $DATA/android/flavor 2>/dev/null)
		mkdir -p $DATA/android; rm -f $DATA/android/ramdisk.img; sync
		echo "android ($NEWFL): system -> ${PD}3"; write_part android/system.img ${PD}3 || exit 1
		echo "android ($NEWFL): vendor -> ${PD}4"; write_part android/vendor.img ${PD}4 || exit 1
		zero_part ${PD}5 4
		if [ -e android/WIPE ] || [ "$NEWFL" != "$OLDFL" ]; then zero_part ${PD}6 8; echo "android data wiped (Android formats it on first boot)"; fi
		cp android/ramdisk.img $DATA/android/ramdisk.img; echo $NEWFL > $DATA/android/flavor
		echo "android installed: $NEWFL"
	fi
	if [ -f linux/nura.tar.gz ]; then
		echo "linux: unpacking rootfs..."
		rm -rf $L/nura.new; mkdir -p $L/nura.new
		gzip -dc linux/nura.tar.gz | tar xf - -C $L/nura.new || { echo "ERROR unpacking rootfs"; rm -rf $L/nura.new; exit 1; }
		[ -x $L/nura.new/sbin/init ] || { echo "ERROR: rootfs has no /sbin/init"; rm -rf $L/nura.new; exit 1; }
		rm -rf $L/nura.old; [ -d $L/nura ] && mv $L/nura $L/nura.old
		mv $L/nura.new $L/nura; : > $L/nura_mode; sync
		rm -rf $L/nura.old
		echo "linux installed"
	fi
	if [ -f fox/ramdisk.img ]; then
		mkdir -p $L/fox; cp fox/ramdisk.img $L/fox/ramdisk.img.new && mv $L/fox/ramdisk.img.new $L/fox/ramdisk.img; echo "fox installed"
	fi
	if [ -d overlay-nura ] && [ -d $L/nura ]; then
		cp -a overlay-nura/. $L/nura/ && echo "overlay-nura applied"
	fi
	if [ -f recovery-slot.img ]; then
		S=$(stat -c %s recovery-slot.img)
		[ $S -gt 0 ] && [ $S -le $SLOT_MAX ] || { echo "recovery-slot.img: bad size $S"; exit 1; }
		M=$(md5sum recovery-slot.img | cut -d' ' -f1)
		echo "writing kernel/recovery image ($S bytes) to recovery slot..."
		if [ -b ${ZH960_SLOTDEV:-/dev/mmcblk0p1} ] || [ -n "$ZH960_SLOTDEV" ]; then SD=${ZH960_SLOTDEV:-/dev/mmcblk0p1}; SK=0
		else SD=/dev/mmcblk0; SK=$((SLOT_OFF/2048)); fi	# ядро без blkdevparts (старая разметка) — запись со смещением по всему диску
		dd if=recovery-slot.img of=$SD bs=2048 seek=$SK conv=fsync,notrunc 2>/dev/null
		echo 3 > /proc/sys/vm/drop_caches 2>/dev/null
		R=$(dd if=$SD bs=2048 skip=$SK count=$((S/2048+1)) 2>/dev/null | head -c $S | md5sum | cut -d' ' -f1)
		[ "$R" = "$M" ] && echo "image written, md5 OK (active on next boot)" || { echo "ERROR: slot md5 mismatch! do NOT reboot, repeat the install"; exit 1; }
	fi
	cd /; rm -rf $STAGE; sync
	echo "done"
}

install_net() {
	need_data
	echo "USB net: 10.55.0.2:2222"
	echo "on PC: scripts/zh960_recovery_install.sh pkg.tar"
	echo "waiting for package..."
	nc -l -p 2222 </dev/null | unpack_stage -
	[ -d $STAGE ] || exit 1
	finish_install
}

install_sd() {
	need_data
	mkdir -p /mnt/sd
	mountpoint -q /mnt/sd || {
		for dev in /dev/mmcblk1p1 /dev/mmcblk1; do
			[ -b $dev ] && mount -t vfat -o ro $dev /mnt/sd 2>/dev/null && break
		done
	}
	mountpoint -q /mnt/sd || { echo "SD card not found / not mountable (FAT32/MBR needed)"; exit 1; }
	P=$(ls -t /mnt/sd/zh960-*.tar 2>/dev/null | head -n 1)
	[ -n "$P" ] || { echo "no zh960-*.tar on the card"; umount /mnt/sd; exit 1; }
	echo "package: $P"
	unpack_stage "$P"
	umount /mnt/sd
	finish_install
}

do_wipe() {
	need_data
	zero_part ${PD}6 8; zero_part ${PD}5 4; sync
	echo "Android data wiped (Android formats it on first boot)"
}

do_format_linux() {
	# форматирует ТОЛЬКО p2 (linux) — вместе со всеми флагами; Nura и Fox после этого надо ставить пакетом
	cd /; umount $DATA 2>/dev/null || { echo "cannot unmount $DATA"; exit 1; }
	mke2fs -q -t ext4 -L zh960-linux ${PD}2 || { echo "mke2fs failed"; exit 1; }
	mount -t ext4 -o rw,noatime ${PD}2 $DATA && mkdir -p $L && echo "linux partition formatted (empty): install a package with linux/nura.tar.gz"
}

do_logs() {
	echo "version: $(uname -r) $(uname -v | cut -c1-24)"
	echo "free /data: $(df -h $DATA 2>/dev/null | tail -n 1 | tr -s ' ' | cut -d' ' -f4)"
	echo "default OS: $(cur_default)"
	for f in android_failed android_mode fox_mode nura_mode; do [ -e $L/$f ] && echo "flag: $f"; done
	[ -f $DATA/android/ramdisk.img ] && echo "android: $(cat $DATA/android/flavor 2>/dev/null)" || echo "android: not installed"
	[ -f $L/fox/ramdisk.img ] && echo "fox: installed" || echo "fox: not installed"
	[ -x $L/nura/sbin/init ] && echo "linux: installed" || echo "linux: not installed"
	echo "--- dmesg tail ---"
	dmesg | tail -n 12
}

case $1 in
menu) menu ;;
boot) do_boot $2 ;;
default) do_default ;;
install-net) install_net ;;
install-sd) install_sd ;;
install-file) unpack_stage "$2"; finish_install ;;
wipe-android) do_wipe ;;
format-linux) do_format_linux ;;
logs) do_logs ;;
*) echo "usage: recovery.sh menu|boot|default|install-net|install-sd|install-file|wipe-android|format-linux|logs"; exit 2 ;;
esac
