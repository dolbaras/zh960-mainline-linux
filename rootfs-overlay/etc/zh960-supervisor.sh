#!/bin/sh
# Режим «хаб» (ядро Android 3.4): запускает и перезапускает службы Alpine без init. Время и сеть настраиваются здесь.
export PATH=/opt/ha/bin:/usr/sbin:/usr/bin:/sbin:/bin HOME=/root
exec > /var/log/supervisor.log 2>&1
hostname zh960
# ядро Android: сокеты доступны только группе inet (3003, ANDROID_PARANOID_NETWORK) — добавляем её системным пользователям
grep -q '^inet:' /etc/group || echo 'inet:x:3003:root,mosquitto,chrony,dropbear,nobody' >> /etc/group
grep -q '^net_raw:' /etc/group || echo 'net_raw:x:3004:root,chrony' >> /etc/group
ln -sf /usr/share/zoneinfo/Europe/Kyiv /etc/localtime
printf 'nameserver 1.1.1.1\nnameserver 8.8.8.8\n' > /etc/resolv.conf
mkdir -p /var/lib/misc /var/empty /run/sshd /var/lib/mosquitto /var/lib/chrony /run/mosquitto /var/log
chown mosquitto /var/lib/mosquitto; chown chrony /var/lib/chrony
chmod 755 /; chmod 700 /root /root/.ssh; chmod 600 /root/.ssh/authorized_keys
[ -f /etc/dropbear/dropbear_ed25519_host_key ] || dropbearkey -t ed25519 -f /etc/dropbear/dropbear_ed25519_host_key
# policy routing Android (netd остановлен, но правила могли остаться): гарантируем main
ip rule add from all lookup main pref 100 2>/dev/null
# USB-линк (RNDIS): адрес планшета + DHCP для ПК
ip link set lo up
i=0; while [ $i -lt 60 ] && [ ! -d /sys/class/net/rndis0 ]; do sleep 1; i=$((i+1)); done
ip link set rndis0 up; ip addr add 10.55.0.2/24 dev rndis0
respawn() { while :; do "$@"; sleep 5; done; }
respawn busybox-extras udhcpd -f /etc/udhcpd-rndis.conf &
# sshd (OpenSSH 10) требует PR_SET_NO_NEW_PRIVS (ядро >=3.5), на ядре 3.4 используем dropbear
respawn /usr/sbin/dropbear -F -E -s -r /etc/dropbear/dropbear_ed25519_host_key -p 22 &
respawn busybox-extras telnetd -F -l /bin/sh -b 10.55.0.2 &
# Wi-Fi: wpa_supplicant (nl80211) + DHCP-клиент
i=0; while [ $i -lt 60 ] && [ ! -d /sys/class/net/wlan0 ]; do sleep 1; i=$((i+1)); done
if [ -d /sys/class/net/wlan0 ]; then
	ip link set wlan0 up
	mkdir -p /run/wpa_supplicant
	wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_supplicant.conf -P /run/wpa.pid
	respawn udhcpc -f -i wlan0 -s /usr/share/udhcpc/default.script &
fi
respawn /usr/sbin/mosquitto -c /etc/mosquitto/mosquitto.conf &
respawn /usr/sbin/chronyd -d -f /etc/chrony/chrony.conf &
( sleep 15; respawn /usr/local/bin/zh960-sensors.py ) &
( sleep 20; respawn /usr/local/bin/zh960-display.py ) &
( sleep 25; respawn /usr/local/bin/zh960-ble.py ) &
( sleep 30; respawn nice -n 5 /opt/ha/bin/hass -c /root/ha-config ) &
echo "supervisor: готово $(date)"
wait
