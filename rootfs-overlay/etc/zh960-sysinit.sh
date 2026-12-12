#!/bin/sh
# Первичная инициализация системы Alpine на ZH960 (запускается busybox init)
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
mount -t proc proc /proc 2>/dev/null
mount -t sysfs sys /sys 2>/dev/null
mount -t devpts devpts /dev/pts 2>/dev/null || { mkdir -p /dev/pts; mount -t devpts devpts /dev/pts; }
mount -t tmpfs -o mode=1777 tmpfs /tmp
mount -t tmpfs tmpfs /run
# нет RTC и интернета: берём время хотя бы из штампа сборки rootfs (ПК потом поправит через ssh date -s)
[ -f /etc/zh960-time-stamp ] && date -s @$(cat /etc/zh960-time-stamp) >/dev/null
hostname zh960
ifconfig lo up
i=0; while [ $i -lt 60 ] && [ ! -d /sys/class/net/usb0 ]; do sleep 1; i=$((i+1)); done
ifconfig usb0 10.55.0.2 netmask 255.255.255.0 up
# маршрут и DNS на случай, если на ПК включён NAT (scripts/host_enable_internet.sh); без NAT ничему не мешает
ip route add default via 10.55.0.1 dev usb0 metric 600 2>/dev/null
printf 'nameserver 1.1.1.1\nnameserver 8.8.8.8\n' > /etc/resolv.conf
ln -sf /usr/share/zoneinfo/Europe/Kyiv /etc/localtime
mkdir -p /var/lib/mosquitto /var/lib/chrony /run/mosquitto
chown mosquitto /var/lib/mosquitto 2>/dev/null
chown chrony /var/lib/chrony 2>/dev/null
mkdir -p /var/lib/misc /var/empty /run/sshd
[ -f /etc/ssh/ssh_host_ed25519_key ] || ssh-keygen -A
chmod 700 /root /root/.ssh; chmod 600 /root/.ssh/authorized_keys
echo "zh960 sysinit готов: $(date)" > /dev/kmsg
