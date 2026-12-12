#!/bin/sh
# Поднимает CONSYS MT6582 (Wi-Fi/BT) на mainline-ядре: modules -> launcher -> BT (hci0) и/или Wi-Fi (wlan0).
# usage: zh960-consys-up [bt|wifi|all]   (по умолчанию all)
WHAT=${1:-all}
LIBEXEC=/usr/libexec/zh960
FW=/usr/share/zh960/firmware/
LOG=/run/consys-up.log
exec >>$LOG 2>&1
echo "=== consys-up $WHAT $(date) ==="

modprobe mtk_btif_drv && modprobe mtk_stp_wmt_soc && modprobe mtk_stp_bt_soc || exit 1
[ -c /dev/stpwmt ] || mknod /dev/stpwmt c 190 0
[ -c /dev/stpbt ]  || mknod /dev/stpbt c 192 0

# резидентный launcher: качает патч прошивки и ведёт рукопожатие WMT
if ! pidof mtk_stp_launcher >/dev/null; then
	$LIBEXEC/mtk_stp_launcher -m 3 -p $FW >/run/launcher.log 2>&1 &
	sleep 3
fi
# PSM (глубокий сон чипа) выключаем на время подъёма: сон внутри перехода func-on вешает стек STP
echo '0 0' > /proc/driver/wmt_dbg 2>/dev/null

if [ "$WHAT" = bt ] || [ "$WHAT" = all ]; then
	modprobe bluetooth; modprobe hci_vhci; modprobe hidp; modprobe uhid
	pidof stpbt-vhci-bridge >/dev/null || { $LIBEXEC/stpbt-vhci-bridge >/run/bridge.log 2>&1 & sleep 2; }
	echo "BT: $(ls /sys/class/bluetooth 2>&1)"
fi

if [ "$WHAT" = wifi ] || [ "$WHAT" = all ]; then
	modprobe mtk_wmt_wifi_soc
	[ -c /dev/wmtWifi ] || mknod /dev/wmtWifi c 155 0
	modprobe cfg80211
	modprobe wlan_gen2
	echo 1 > /dev/wmtWifi
	for i in $(seq 1 20); do [ -d /sys/class/net/wlan0 ] && break; sleep 1; done
	[ -d /sys/class/net/wlan0 ] && echo "WLAN0 UP: $(cat /sys/class/net/wlan0/address)" || echo "WLAN0 FAIL"
fi
