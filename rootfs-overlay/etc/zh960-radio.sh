#!/bin/sh
# Радиочасть на mainline-ядре: CONSYS (Wi-Fi+BT) -> wpa_supplicant + DHCP -> dbus + bluetoothd.
# Запускается из inittab (::once). Журнал: /tmp/radio.log. Сети берутся из /data/linux/wpa_supplicant.conf (копия Android-конфига).
exec >>/tmp/radio.log 2>&1
echo "=== zh960-radio $(date) ==="
export PATH=/usr/sbin:/usr/bin:/sbin:/bin:/usr/local/bin
/usr/local/bin/zh960-consys-up.sh all

# Wi-Fi: конфиг без Android-специфичных строк
if [ -f /data/linux/wpa_supplicant.conf ] && [ -d /sys/class/net/wlan0 ]; then
	{
		echo "ctrl_interface=/run/wpa_supplicant"; echo "update_config=0"
		grep -vE '^[[:space:]]*(disabled=|ctrl_interface|update_config|driver_param|p2p_|external_sim|tdls_|config_methods|device_type|os_version|device_name|manufacturer|model_|serial_number|disable_scan_offload)' /data/linux/wpa_supplicant.conf
	} > /etc/wpa_supplicant.conf
	chmod 600 /etc/wpa_supplicant.conf
	mkdir -p /run/wpa_supplicant
	ip link set wlan0 up
	wpa_supplicant -B -D nl80211 -i wlan0 -c /etc/wpa_supplicant.conf
	# -b: после неудачи продолжает в фоне; метрика ниже, чем у маршрута через USB
	udhcpc -b -i wlan0 -p /run/udhcpc.wlan0.pid
fi

# Bluetooth: D-Bus + BlueZ
mkdir -p /run/dbus
[ -S /run/dbus/system_bus_socket ] || dbus-daemon --system --fork
pidof bluetoothd >/dev/null || setsid /usr/lib/bluetooth/bluetoothd -n </dev/null >/tmp/bluetoothd.log 2>&1 &
sleep 2
echo "radio готов: $(ls /sys/class/net | tr '\n' ' ') $(ls /sys/class/bluetooth 2>/dev/null)"
