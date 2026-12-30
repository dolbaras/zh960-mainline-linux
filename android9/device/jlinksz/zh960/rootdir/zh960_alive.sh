#!/system/bin/sh
# Сторож связи: пишет в /hostdata/linux/android_alive аптайм, пока Android жив. Кормилец WDT в initramfs (init.c)
# при наличии флага /hostdata/linux/android_watch и устаревшей метке (>300 с) перестаёт кормить WDT -> сброс -> Nura.
# Режим «watch» требует ещё и сетевой связи: ПК по USB (10.55.0.1/10.55.0.10), роутер (192.168.1.1) или адреса из /hostdata/linux/watch_hosts.
while :; do
	U=$(cut -d. -f1 /proc/uptime)
	OK=0
	if [ ! -e /hostdata/linux/android_watch ]; then
		OK=1
	else
		for h in 10.55.0.1 10.55.0.10 192.168.1.1 $(cat /hostdata/linux/watch_hosts 2>/dev/null); do
			if ping -c1 -W2 $h >/dev/null 2>&1; then OK=1; break; fi
		done
	fi
	[ $OK = 1 ] && echo $U > /hostdata/linux/android_alive
	sleep 10
done
