#!/bin/sh
# Экран статуса на встроенном дисплее (fbcon tty1): адрес, время, нагрузка, память, состояние сервисов.
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
T=/dev/tty1
dmesg -n 1
while :; do
	UP=$(cut -d. -f1 /proc/uptime)
	IP=$(ifconfig usb0 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')
	HA=нет; wget -q -O /dev/null -T 3 http://127.0.0.1:8123/ 2>/dev/null && HA=работает
	MQ=нет; pidof mosquitto >/dev/null && MQ=работает
	LINK=$(cat /sys/class/net/usb0/carrier 2>/dev/null)
	MEM=$(free -m | awk '/Mem:/ {print $3 "/" $2 " МБ"}')
	{
		printf '\033[2J\033[H\033[?25l'
		echo "  ZH960 — Alpine Linux + Home Assistant"
		echo "  ------------------------------------"
		echo "  Ядро:        $(uname -r)"
		echo "  Время:       $(date '+%Y-%m-%d %H:%M:%S')"
		echo "  Аптайм:      $((UP/3600)) ч $((UP%3600/60)) мин"
		echo "  Нагрузка:    $(cut -d' ' -f1-3 /proc/loadavg)"
		echo "  Память:      $MEM"
		echo "  USB-сеть:    ${IP:-нет адреса} (линк: ${LINK:-0})"
		echo "  Home Assist: $HA   (порт 8123)"
		echo "  MQTT:        $MQ   (порт 1883)"
		echo "  SSH:         root@${IP:-?}"
	} > $T 2>/dev/null
	sleep 15
done
