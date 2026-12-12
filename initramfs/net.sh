#!/bin/busybox sh
# Запускается из init: поднимает usb0 (g_ether) со статическим адресом и telnetd. Лог — /dev/kmsg.
/bin/busybox --install -s /bin
export PATH=/bin
mkdir -p /dev/pts /tmp /root
mount -t devpts devpts /dev/pts
log() { echo "net.sh: $*" > /dev/kmsg; }
i=0
while [ $i -lt 60 ] && [ ! -d /sys/class/net/usb0 ]; do sleep 1; i=$((i+1)); done
if [ ! -d /sys/class/net/usb0 ]; then
	log "usb0 не появился за 60 с"; ls /sys/class/net > /dev/kmsg; ls /sys/class/udc > /dev/kmsg 2>&1; exit 1
fi
ifconfig usb0 10.55.0.2 netmask 255.255.255.0 up
log "usb0 поднят: $(ifconfig usb0 | head -2 | tr '\n' ' ')"
mkdir -p /var/lib/misc /etc
printf 'start 10.55.0.10\nend 10.55.0.20\ninterface usb0\noption subnet 255.255.255.0\nopt router 10.55.0.2\n' > /etc/udhcpd.conf
udhcpd -f /etc/udhcpd.conf &
telnetd -l /bin/sh -F &
while :; do
	log "usb0: $(cat /sys/class/net/usb0/carrier 2>&1) udc: $(cat /sys/class/udc/*/state 2>&1)"
	sleep 20
done
