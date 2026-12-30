#!/bin/bash
source "$(dirname "$(readlink -f "$0")")/adb_guard.sh"
# Цикл обновления: планшет в Linux (Nura/Alpine, ssh на 10.55.0.2) -> записать ~/build/zh960/out/test_boot.img в recovery-слот,
# проверить md5, reboot -f (-> сразу Linux при boot-recovery в misc, иначе Android -> adb reboot recovery), дождаться ssh. Использование: flash_from_linux.sh [команды для выполнения после загрузки...]
cd "$(dirname "$0")/.."
I=${IMG:-$HOME/build/zh960/out/test_boot.img}; SH="$PWD/scripts/sh6.sh"
# адрес планшета: по USB (10.55.0.2), если кабеля нет — по Wi-Fi ($ZH960_WIFI_IP, как в sh6.sh)
HOST=10.55.0.2; ping -c1 -W2 $HOST >/dev/null 2>&1 || HOST=${ZH960_WIFI_IP:-192.168.1.42}
M=$(md5sum "$I" | cut -d' ' -f1)
scp -i ~/build/zh960/ssh/id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR "$I" root@$HOST:/tmp/test_boot.img || exit 1
R=$("$SH" 'S=$(stat -c %s /tmp/test_boot.img); busybox dd if=/tmp/test_boot.img of=/dev/mmcblk0 bs=2048 seek=$((0x3900000/2048)) conv=fsync 2>/dev/null; busybox dd if=/dev/mmcblk0 bs=2048 skip=$((0x3900000/2048)) count=$((S/2048+1)) 2>/dev/null | head -c $S | md5sum | cut -d" " -f1')
[ "$R" = "$M" ] || { echo "md5 не совпал: $R != $M"; exit 2; }
echo "образ записан, md5 OK"
timeout 15 "$SH" 'sync; reboot -f'
# С командой boot-recovery в misc (scripts/zh960_drop_android.sh bcb) LK сразу грузит recovery = Linux;
# без неё (или пока Android есть) — через Android и adb reboot recovery.
for i in $(seq 1 90); do
	sleep 4; ping -c1 -W1 $HOST >/dev/null 2>&1 && break
	if adb devices | grep -q "device$"; then
		for j in $(seq 1 60); do [ "$(timeout 10 adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ] && break; sleep 3; done
		sleep 10; adb reboot recovery
		for j in $(seq 1 90); do sleep 4; ping -c1 -W1 $HOST >/dev/null 2>&1 && break; done; break
	fi
done
for i in $(seq 1 30); do sleep 3; "$SH" true 2>/dev/null && break; done
"$SH" true 2>/dev/null || { echo "ssh не отвечает"; exit 3; }
for c in "$@"; do echo "\$ $c"; "$SH" "$c"; done
