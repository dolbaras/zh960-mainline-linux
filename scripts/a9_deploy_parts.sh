#!/bin/bash
# Быстрая заливка пересобранных vendor/system/ramdisk Android прямо в разделы (из Nura по ssh): scripts/a9_deploy_parts.sh <pe|los> [vendor] [system] [ramdisk]
# Если планшет в Android — перезагружает его (adb reboot -> Nura, флаг android_mode одноразовый). Запись p3/p4 проверяется md5 по чтению раздела.
source "$(dirname "$0")/adb_guard.sh"
SRC=$(cd "$(dirname "$0")/.." && pwd)
W=${1:?pe|los}; shift
O=$HOME/build/zh960/a9/$W/out/target/product/zh960
T=/tmp/claude-1000
mkdir -p $T
if ping -c1 -W2 10.55.0.2 >/dev/null 2>&1 && command adb -s 10.55.0.2:5555 get-state >/dev/null 2>&1; then
	command adb -s 10.55.0.2:5555 reboot; sleep 45
fi
for i in $(seq 1 40); do timeout 8 "$SRC/scripts/sh6.sh" 'test -d /data/linux/nura' 2>/dev/null && break; sleep 5; done
timeout 8 "$SRC/scripts/sh6.sh" 'uname -v' || { echo "Nura не отвечает"; exit 1; }
# BLE-сканирование (Home Assistant) делит антенну с Wi-Fi: приём падает до ~16 КБ/с против ~390 без него.
# На время заливки Bluetooth выключается; если он был включён — включается обратно при выходе.
if "$SRC/scripts/sh6.sh" 'rfkill list bluetooth | grep -q "Soft blocked: no" && rfkill block bluetooth' </dev/null; then
	trap '"$SRC/scripts/sh6.sh" "rfkill unblock bluetooth" </dev/null' EXIT
fi
for part in "$@"; do
	case $part in
		vendor|system)
			[ $part = vendor ] && P=/dev/mmcblk0p4 || P=/dev/mmcblk0p3
			simg2img $O/$part.img $T/$part.raw 2>/dev/null || cp $O/$part.img $T/$part.raw
			SZ=$(stat -c %s $T/$part.raw); M=$(md5sum < $T/$part.raw | cut -d' ' -f1)
			MB=$((SZ/1048576)); C=8; N=$(( (MB+C-1)/C ))
			# кусками по 8 МБ: передаются только отличающиеся, после обрыва повторный запуск продолжает с места остановки
			for try in 1 2 3; do
				R=$("$SRC/scripts/sh6.sh" "i=0; while [ \$i -lt $N ]; do o=\$((i*$C)); n=$C; [ \$((o+n)) -gt $MB ] && n=\$(($MB-o)); dd if=$P bs=1M skip=\$o count=\$n 2>/dev/null | md5sum | cut -d' ' -f1; i=\$((i+1)); done" </dev/null) || { sleep 10; continue; }
				read -r -d '' -a RS <<<"$R"
				D=(); for ((i=0;i<N;i++)); do
					[ "$(dd if=$T/$part.raw bs=1M skip=$((i*C)) count=$C 2>/dev/null | md5sum | cut -d' ' -f1)" = "${RS[i]}" ] || D+=($i)
				done
				echo "$part: отличается кусков ${#D[@]} из $N"
				[ ${#D[@]} = 0 ] && break
				k=0; for i in "${D[@]}"; do
					k=$((k+1))
					dd if=$T/$part.raw bs=1M skip=$((i*C)) count=$C 2>/dev/null | gzip -1 -c | timeout 900 "$SRC/scripts/sh6.sh" "gzip -dc | dd of=$P bs=1M seek=$((i*C)) iflag=fullblock conv=fsync 2>/dev/null" || echo "кусок $i: обрыв, повторю"
					echo "$(date +%T) $part: $k/${#D[@]}"
				done
			done
			G=$("$SRC/scripts/sh6.sh" "dd if=$P bs=1M count=$MB 2>/dev/null | md5sum | cut -d' ' -f1" </dev/null)
			[ "$G" = "$M" ] && echo "$part: OK ($M)" || { echo "$part: md5 НЕ совпал"; exit 1; } ;;
		ramdisk)
			"$SRC/scripts/sh6.sh" 'cat > /data/android/ramdisk.img.new && mv /data/android/ramdisk.img.new /data/android/ramdisk.img; sync; md5sum /data/android/ramdisk.img' < $O/ramdisk.img
			md5sum $O/ramdisk.img ;;
	esac
done
