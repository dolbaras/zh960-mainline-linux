#!/bin/sh
# Поднимает CONSYS MT6582 (Wi-Fi/BT) на mainline-ядре: modules -> launcher -> BT (hci0) и/или Wi-Fi (wlan0).
# usage: zh960-consys-up.sh [bt|wifi|all]   (по умолчанию all)
WHAT=${1:-all}
C=/root/connsys
LOG=/tmp/consys-up.log
exec >>$LOG 2>&1
echo "=== consys-up $WHAT $(date) ==="
cd $C || exit 1

ins() { lsmod | grep -q "^$(basename $1 .ko | tr - _) " || insmod "$1"; }

ins mtk_btif_drv.ko || exit 1
ins mtk_stp_wmt_soc.ko || exit 1
ins mtk_stp_bt_soc.ko || exit 1
[ -c /dev/stpwmt ] || mknod /dev/stpwmt c 190 0
[ -c /dev/stpbt ]  || mknod /dev/stpbt c 192 0

# резидентный launcher: качает патч прошивки и ведёт рукопожатие WMT
if ! pidof mtk_stp_launcher >/dev/null; then
	./mtk_stp_launcher -m 3 -p /system/etc/firmware/ >/tmp/launcher.log 2>&1 &
	sleep 3
fi
# PSM (глубокий сон чипа) выключаем на время подъёма: сон внутри перехода func-on вешает стек STP
echo '0 0' > /proc/driver/wmt_dbg 2>/dev/null

if [ "$WHAT" = bt ] || [ "$WHAT" = all ]; then
	modprobe bluetooth; modprobe hci_vhci; modprobe hidp; modprobe uhid
	pidof stpbt-vhci-bridge >/dev/null || { ./stpbt-vhci-bridge >/tmp/bridge.log 2>&1 & sleep 2; }
	echo "BT: $(ls /sys/class/bluetooth 2>&1)"
fi

if [ "$WHAT" = wifi ] || [ "$WHAT" = all ]; then
	ins mtk_wmt_wifi_soc.ko
	[ -c /dev/wmtWifi ] || mknod /dev/wmtWifi c 155 0
	modprobe cfg80211
	ins wifi/wlan_gen2.ko
	echo 1 > /dev/wmtWifi
	for i in $(seq 1 20); do [ -d /sys/class/net/wlan0 ] && break; sleep 1; done
	[ -d /sys/class/net/wlan0 ] && echo "WLAN0 UP: $(cat /sys/class/net/wlan0/address)" || echo "WLAN0 FAIL"
fi
