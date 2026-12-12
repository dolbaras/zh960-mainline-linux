#!/bin/bash
# Отказ от Android на ZH960: Linux грузится сам при включении, место Android отдаётся Linux.
# Запуск с ПК, планшет в Linux (ssh 10.55.0.2). Без --yes только показывает, что будет сделано.
#
#   scripts/zh960_drop_android.sh bcb [--yes]        записать «boot-recovery» в misc → LK при каждом включении грузит
#                                                     слот recovery (наш Linux). Android-ядро в слоте boot не трогается.
#   scripts/zh960_drop_android.sh bcb-clear [--yes]  стереть команду (обычная загрузка из слота boot)
#   scripts/zh960_drop_android.sh wipe [--yes]       удалить данные Android из /data (оставить linux, nvram, BT_Addr, lost+found)
#   scripts/zh960_drop_android.sh old-rootfs [--yes] удалить старый Alpine /data/linux/rootfs (копия в backup/)
#   scripts/zh960_drop_android.sh bootslot [--yes]   (НЕ РАБОТАЕТ 2026-12-09: образ из boot не грузится) записать образ Linux в слот boot (IMG=..., по умолчанию
#                                                     images/test_boot.quiet-0912.img); нужен, только если misc сотрут
#   scripts/zh960_drop_android.sh restore-boot [--yes]  вернуть стоковый boot (Lineage) из backup/parts/bootimg.img
#
# Адреса в Linux = адрес Android + 0xb80000 (docs/HARDWARE.md): misc 0x4380000 → 0x4f00000, boot 0x1e80000 → 0x2a00000.
# /data/nvram НЕ удаляется никогда: там калибровка и MAC Wi-Fi (/data/nvram/APCFG/APRDEB/WIFI) и адрес BT.
# Откат всего: backup/full/mmcblk0.img (полный образ 2026-12-05), backup/android-nvram-20261209.tar.
set -e
cd "$(dirname "$0")/.."
SH="$PWD/scripts/sh6.sh"
CMD=$1; YES=; [ "$2" = "--yes" ] && YES=1
MISC=$((0x4f00000)); BOOT=$((0x2a00000)); BOOT_SIZE=$((0xf00000))
run() { if [ -n "$YES" ]; then "$SH" "$1"; else echo "[пробный прогон] на планшете выполнилось бы:"; echo "  $1"; fi; }
scpi() { scp -i ~/build/zh960/ssh/id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR "$1" root@10.55.0.2:"$2"; }

case "$CMD" in
bcb)
	"$SH" "dd if=/dev/mmcblk0 bs=2048 skip=$((MISC/2048)) count=1 2>/dev/null | tr -d '\\0' | head -c 64; echo ' <- сейчас в misc'"
	run "printf 'boot-recovery' | dd of=/dev/mmcblk0 bs=1 seek=$MISC conv=notrunc,fsync 2>/dev/null; echo 3 > /proc/sys/vm/drop_caches; dd if=/dev/mmcblk0 bs=2048 skip=$((MISC/2048)) count=1 2>/dev/null | head -c 13; echo ' <- записано'" ;;
bcb-clear)
	run "dd if=/dev/zero of=/dev/mmcblk0 bs=1 count=32 seek=$MISC conv=notrunc,fsync 2>/dev/null; echo 3 > /proc/sys/vm/drop_caches; dd if=/dev/mmcblk0 bs=2048 skip=$((MISC/2048)) count=1 2>/dev/null | tr -d '\\0' | wc -c" ;;
wipe)
	"$SH" 'cd /data; for d in * .[!.]*; do [ -e "$d" ] || continue; case "$d" in linux|nvram|lost+found|BT_Addr) echo "оставить: $d";; *) echo "удалить:  $(du -sh "$d" 2>/dev/null | cut -f1)	$d";; esac; done'
	run 'cd /data && for d in * .[!.]*; do [ -e "$d" ] || continue; case "$d" in linux|nvram|lost+found|BT_Addr) ;; *) rm -rf -- "/data/$d";; esac; done; sync; df -h /data | tail -1' ;;
old-rootfs)
	[ -s backup/alpine-rootfs-old-20261209.tar.gz ] || { echo "нет копии backup/alpine-rootfs-old-20261209.tar.gz"; exit 1; }
	"$SH" 'test -e /data/linux/nura_mode && test -x /data/linux/nura/sbin/init' || { echo "Nura не выбран как корень — не удаляю"; exit 1; }
	run 'rm -rf /data/linux/rootfs /data/linux/start.log /data/linux/zh960-start.sh; sync; df -h /data | tail -1' ;;
bootslot|restore-boot)
	if [ "$CMD" = bootslot ]; then I=${IMG:-images/test_boot.quiet-0912.img}; else I=backup/parts/bootimg.img; fi
	S=$(stat -c %s "$I"); [ "$S" -le "$BOOT_SIZE" ] || { echo "$I больше слота boot"; exit 1; }
	M=$(md5sum "$I" | cut -d' ' -f1); echo "образ $I, $S Б, md5 $M"
	[ -n "$YES" ] && scpi "$I" /tmp/boot_slot.img
	run "dd if=/tmp/boot_slot.img of=/dev/mmcblk0 bs=2048 seek=$((BOOT/2048)) conv=notrunc,fsync 2>/dev/null; echo 3 > /proc/sys/vm/drop_caches; dd if=/dev/mmcblk0 bs=2048 skip=$((BOOT/2048)) count=$((S/2048+1)) 2>/dev/null | head -c $S | md5sum; rm -f /tmp/boot_slot.img" ;;
*) sed -n 2,17p "$0"; exit 1 ;;
esac
