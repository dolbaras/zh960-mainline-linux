#!/bin/busybox sh
# Запускается из init (PID 1) в режиме ROOTFS_BOOT. Разметка (docs/LAYOUT.md): ядро режет eMMC по blkdevparts из cmdline (DTS):
#   p1 recovery-слот, p2 linux (ext4, /data), p3 system, p4 vendor, p5 cache, p6 adata (Android /data).
# Загрузка: Nura (/data/linux/nura) | Android (p3..p6 + /data/android/ramdisk.img) | Fox (/data/linux/fox/ramdisk.img) | аварийное recovery.
# Старая разметка (один ext4 userdata со смещением 0x59c00000) поддержана только для Nura — до миграции (scripts/zh960_migrate_layout.sh).
# Смещение: физический адрес eMMC в Linux = Android-адрес + 0xb80000; usrdata = 0x59080000 -> 0x59c00000.
/bin/busybox --install -s /bin
export PATH=/bin
log() { echo "boot.sh: $*" > /dev/kmsg; [ -d /data/linux ] && echo "$(cut -d. -f1 /proc/uptime) $*" >> /data/linux/boot.log; }
i=0; while [ ! -b /dev/mmcblk0 ] && [ $i -lt 30 ]; do sleep 1; i=$((i+1)); done
mkdir -p /data /newroot
# recovery: удержание VOL+/VOL− в первые 1,5 с (подсказка на экране), флаг /data/linux/recovery_mode (одноразовый)
# или неудача монтирования /data (ниже). Меню — /bin/recovery (initramfs/recovery.c), действия — /etc/recovery.sh
echo "ZH960: hold VOL+ = Fox recovery, VOL- = rescue menu" > /dev/tty0 2>/dev/null
REC=0; FOX=0
/bin/recovery --keys 15; K=$?
[ $K = 10 ] && FOX=1	# VOL+ -> Fox (OrangeFox), VOL- -> аварийное recovery (малое, из initramfs)
[ $K = 11 ] && REC=1
run_recovery() {
	# сеть по USB (usb0 10.55.0.2, telnetd, dhcp) — для установки пакетов с ПК и аварийной оболочки
	/bin/busybox sh /etc/net.sh &
	NETPID=$!
	/bin/recovery; rc=$?
	log "recovery завершён rc=$rc"
	# дальше загрузка своей ОС: сеть и оболочка recovery не нужны (Nura/Android поднимут usb0 сами)
	kill $NETPID 2>/dev/null; killall telnetd udhcpd 2>/dev/null; ifconfig usb0 down 2>/dev/null
}
# модули ядра для Android/Fox из rootfs Nura (версия совпадает с ядром); modprobe -d не работает — find + insmod
MD=/data/linux/nura/lib/modules/$(uname -r)
cmod() {
	f=$(find $MD -name "$1.ko*" -o -name "$(echo $1 | tr _ -).ko*" -o -name "$(echo $1 | tr - _).ko*" 2>/dev/null | head -1)
	[ -n "$f" ] || { log "нет модуля $1"; return; }
	o=$(insmod "$f" 2>&1) || log "insmod $1: $o"
}
# встроенный g_ether (нужен Nura и аварийной оболочке) занимает USB-контроллер; для adb Android/Fox нужен свой gadget (configfs) —
# отвязываем legacy-гаджет через sysfs (драйвер остаётся в ядре, Nura при следующей загрузке снова получает g_ether)
unbind_gadget() {
	for g in /sys/bus/gadget/devices/*; do
		[ -e "$g/driver" ] || continue
		echo "$(basename $g)" > "$g/driver/unbind" 2>/dev/null && log "отвязан гаджет $(basename $g)"
	done
}
# корень = распакованный ramdisk (tmpfs) и переход в его /init; общая часть Android и Fox
enter_ramdisk() {	# <ramdisk.img> <наименование>
	mount -t tmpfs -o mode=755 tmpfs /newroot; log "ramdisk: tmpfs"; sync
	( cd /newroot && gzip -dc "$1" | cpio -idm ) 2>/data/linux/cpio.err; log "ramdisk: распакован"; sync
	mkdir -p /newroot/hostdata /newroot/proc /newroot/sys /newroot/dev
	[ -f /data/linux/adb_keys ] && cp /data/linux/adb_keys /newroot/adb_keys
	[ -s /data/linux/bdaddr ] || cat /proc/sys/kernel/random/uuid | tr -d '-' | sed 's/^\(..\)\(..\)\(..\)\(..\)\(..\).*/02:\1:\2:\3:\4:\5/' > /data/linux/bdaddr
	cp /data/linux/bdaddr /newroot/bdaddr
	mount --bind /data /newroot/hostdata; log "ramdisk: hostdata"; sync
	if [ "$3" = fresh ]; then
		# init Android 12 (Fox) сам монтирует /proc /sys /dev на первом этапе и падает, если они уже смонтированы — отдаём чистые
		echo 8 4 1 7 > /proc/sys/kernel/printk; log "switch_root -> $2 (чистые proc/sys/dev)"; sync
		umount -l /proc /sys /dev 2>/dev/null
		exec switch_root /newroot /init </dev/null >/dev/null 2>&1
	fi
	mount --move /proc /newroot/proc; mount --move /sys /newroot/sys; mount --move /dev /newroot/dev
	# в pstore (журнал сбоя) должны попадать и INFO-сообщения init (по умолчанию loglevel=4 их отсекает), без ограничения частоты
	echo 8 4 1 7 > /proc/sys/kernel/printk
	echo on > /proc/sys/kernel/printk_devkmsg
	log "switch_root -> $2"; sync
	# stdio -> /dev/null: иначе zygote наследует /dev/tty0 и system_server падает («Not whitelisted : /dev/tty0»)
	exec switch_root /newroot /init </dev/null >/dev/null 2>&1
}
LAYOUT=0
i=0; while [ ! -b /dev/mmcblk0p2 ] && [ $i -lt 5 ]; do sleep 1; i=$((i+1)); done
if [ -b /dev/mmcblk0p2 ] && mount -t ext4 -o rw,noatime /dev/mmcblk0p2 /data 2>/dev/null; then
	LAYOUT=2
elif losetup -o $((0x59c00000)) /dev/loop0 /dev/mmcblk0 && mount -t ext4 -o rw,noatime /dev/loop0 /data; then
	LAYOUT=1; log "СТАРАЯ разметка (userdata одним ext4): Android недоступен до миграции"
fi
if [ $LAYOUT != 0 ]; then
	# отладка (флаг android_debug): журнал ядра пишется на /data/linux (переживает switch_root), чтобы видеть причину сбоя/паники
	if [ -e /data/linux/android_debug ]; then
		exec 2>>/data/linux/boot.trace; set -x
		[ -f /data/linux/early_kmsg.txt ] && mv /data/linux/early_kmsg.txt /data/linux/early_kmsg.prev.txt
		( cat /proc/kmsg > /data/linux/early_kmsg.txt 2>/dev/null & )
		mount -o remount,sync /data   # синхронная запись: журнал переживает мгновенный сброс при старте Android
	fi
	# метки защиты загрузки Android прошлого запуска снимаем при любой загрузке
	rm -f /data/linux/android_guard /data/linux/android_ok /data/linux/android_alive
	if [ -e /data/linux/recovery_mode ]; then rm -f /data/linux/recovery_mode; sync; FOX=1; fi
	if [ $REC = 1 ]; then log "recovery (аварийное)"; run_recovery; fi
	# --- Fox (OrangeFox): удержание VOL+, флаг recovery_mode (из Nura/Android) или fox_mode ---
	if [ -e /data/linux/fox_mode ]; then rm -f /data/linux/fox_mode; sync; FOX=1; fi
	if [ $FOX = 1 ]; then
		if [ -f /data/linux/fox/ramdisk.img ] && [ -d $MD ]; then
			log "Fox: загрузка"
			# сторож как у Android: Fox должен создать android_ok (init.recovery.zh960.rc) за 15 минут, иначе сброс -> Nura
			echo $(( $(cut -d. -f1 /proc/uptime) + 900 )) > /data/linux/android_guard; rm -f /data/linux/android_failed; sync
			unbind_gadget
			cmod usb_f_fs
			enter_ramdisk /data/linux/fox/ramdisk.img Fox fresh
		fi
		log "Fox не установлен (/data/linux/fox/ramdisk.img) — аварийное recovery"
		run_recovery
	fi
	# что грузить: одноразовый флаг android_mode либо постоянный выбор /data/linux/boot_default (nura|android; старые pe|los = android);
	# неудавшийся Android (метка android_failed от сторожа) постоянный выбор отключает, пока пользователь явно не выберет Android
	WANT=0
	DEF=$(cat /data/linux/boot_default 2>/dev/null)
	if [ -e /data/linux/android_mode ]; then
		WANT=1
	elif { [ "$DEF" = android ] || [ "$DEF" = pe ] || [ "$DEF" = los ]; } && [ ! -e /data/linux/android_failed ]; then
		WANT=1
	fi
	A=/data/android
	if [ $WANT = 1 ] && [ $LAYOUT = 2 ] && [ -f $A/ramdisk.img ] && [ -b /dev/mmcblk0p3 ] && [ -b /dev/mmcblk0p6 ]; then
		log "Android: загрузка ($(cat $A/flavor 2>/dev/null))"
		# одноразовый режим: флаг снимается сразу, чтобы зависший Android не запер планшет; постоянный режим — файл android_sticky
		[ -e /data/linux/android_sticky ] || { rm -f /data/linux/android_mode; sync; }
		# защита: если Android не создаст /data/linux/android_ok за 15 минут, кормилец WDT остановится -> сброс -> Nura
		rm -f /data/linux/android_failed
		echo $(( $(cut -d. -f1 /proc/uptime) + 900 )) > /data/linux/android_guard; sync
		if [ -d $MD ]; then
			for m in gpu-sched lima zh960-cpufreq soundcore snd snd-timer snd-pcm mt6582-afe uinput uhid fuse usb_f_fs; do cmod $m; done
		else
			log "Android: нет каталога модулей $MD"
		fi
		# CONSYS (Wi-Fi/BT): модули ядра грузим здесь (из rootfs Nura), launcher и func-on Wi-Fi запускает init Android (zh960_consys*).
		# wlan_gen2 грузит init Android ПОСЛЕ запуска launcher (как Nura; иначе insmod вешает планшет -> WDT). При insmod драйвер WMT читает /system/etc/firmware/WMT_SOC.cfg — в initramfs подставляем каталог Nura.
		NU=/data/linux/nura
		if [ -d $NU/usr/share/zh960/firmware ]; then
			mkdir -p /system/etc/firmware /etc/firmware /lib/firmware
			mount --bind $NU/usr/share/zh960/firmware /system/etc/firmware
			mount --bind $NU/etc/firmware /etc/firmware
			mount --bind $NU/lib/firmware /lib/firmware
			echo $NU/lib/firmware > /sys/module/firmware_class/parameters/path 2>/dev/null
			for m in mtk_btif_drv mtk_stp_wmt_soc mtk_stp_bt_soc mtk_wmt_wifi_soc cfg80211; do cmod $m; done
		fi
		unbind_gadget
		enter_ramdisk $A/ramdisk.img Android
	fi
	[ $WANT = 1 ] && log "Android не загружен (нет установки или старая разметка)"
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
	run_recovery
fi
exec /bin/busybox sh /etc/net.sh
