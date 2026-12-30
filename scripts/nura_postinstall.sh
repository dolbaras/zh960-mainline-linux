#!/bin/sh
# Идемпотентная пост-установка Nura на ZH960: собирает все ручные правки rootfs, которые не делают скрипты apk
# (apk --root не выполняет pre/post-install). Запускать НА планшете от root, в работающей Nura:
#   scripts/sh6.sh 'sh -s' < scripts/nura_postinstall.sh
# (для свежей установки в /data/linux/nura сначала chroot: chroot /data/linux/nura /bin/busybox sh -s < nura_postinstall.sh с PATH)
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
say() { echo "[postinstall] $*"; }

# 1. /etc/shadow должен читаться группой shadow (unix_chkpwd — setgid shadow), иначе экран блокировки Phosh отклоняет любой пароль
if getent group shadow >/dev/null; then chgrp shadow /etc/shadow; chmod 640 /etc/shadow; say "shadow 0640 root:shadow"; fi

# 2. dbus-daemon-launch-helper: группа messagebus (иначе не стартуют системные службы по активации: UPower, UDisks2...)
[ -e /usr/libexec/dbus-daemon-launch-helper ] && getent group messagebus >/dev/null && \
	{ chgrp messagebus /usr/libexec/dbus-daemon-launch-helper; chmod 4750 /usr/libexec/dbus-daemon-launch-helper; say "dbus helper messagebus"; }

# 3. группы пользователя
for g in wheel video input audio render netdev plugdev; do
	getent group $g >/dev/null && addgroup user $g 2>/dev/null
done

# 4. usr-merge не выполнен: модули/прошивки там, где их ищет ядро/udev
[ -e /lib/modules ] || ln -s ../usr/lib/modules /lib/modules
mkdir -p /lib/firmware && [ -d /usr/lib/firmware ] && cp -an /usr/lib/firmware/. /lib/firmware/ 2>/dev/null

# 5. хост: chassis (Phosh определяет тип устройства; на openrc отдаёт zh960-hostnamed из пакета device-jlinksz-zh960)
[ -f /etc/machine-info ] || printf 'PRETTY_HOSTNAME="Jlinksz ZH960"\nCHASSIS="tablet"\nHARDWARE_VENDOR="Jlinksz"\nHARDWARE_MODEL="ZH960"\n' > /etc/machine-info

# 6. службы
# polkit и upower запускаются D-Bus по требованию: служба OpenRC polkit проигрывает имя на шине и висит «failed»
for s in dbus elogind networkmanager wpa_supplicant bluetooth chronyd zh960-connsys iio-sensor-proxy postmarketos-zram-swap tinydm udev-postmount local sshd mosquitto homeassistant zh960-sensors; do
	[ -e /etc/init.d/$s ] && rc-update add $s default >/dev/null 2>&1
done
say "службы включены"

# 6b. Home Assistant: venv /opt/ha (скопировать из старого rootfs: cp -a /data/linux/rootfs/opt/ha /opt/ha) и пользователь hass
getent group hass >/dev/null || addgroup -S hass
getent passwd hass >/dev/null || adduser -S -D -H -h /var/lib/homeassistant -s /sbin/nologin -G hass hass
mkdir -p /var/lib/homeassistant && chown -R hass:hass /var/lib/homeassistant
# pip от root с umask 077 оставляет пакеты нечитаемыми для hass (случай infrared_protocols 2026-12-09)
[ -d /opt/ha ] && chmod -R a+rX /opt/ha

# 7. сессия Phosh
command -v tinydm-set-session >/dev/null && tinydm-set-session -f -s /usr/share/wayland-sessions/phosh.desktop && say "сессия phosh"

# 8. каталоги пользователя
chown -R user:user /home/user 2>/dev/null
say "готово"

# 9. SSH только по ключам (пароли короткие/цифровые; планшет в Wi-Fi). Ключ ПК: ~/build/zh960/ssh/id_ed25519
if [ -s /root/.ssh/authorized_keys ]; then
	mkdir -p /etc/ssh/sshd_config.d
	printf 'PermitRootLogin prohibit-password\nPasswordAuthentication no\nKbdInteractiveAuthentication no\n' > /etc/ssh/sshd_config.d/10-zh960.conf
	rc-service sshd checkconfig && rc-service sshd restart >/dev/null 2>&1 && say "sshd: только ключи"
fi

# время: RTC читается верно (ядро с патчем 0007, год от 1968 как у Android) → системное время ставит ядро (hctosys),
# дальше chrony (rtcsync). Служба hwclock не нужна; костыли zh960-time/zh960-blackbox убраны (их чистит и post-upgrade пакета)
rc-update del hwclock boot >/dev/null 2>&1 || true
for s in polkit haveged usb-signaller zh960-time zh960-blackbox modemmanager; do
	for l in /etc/runlevels/*/"$s"; do [ -L "$l" ] && rm -f "$l"; done
done
# журнал загрузки OpenRC (/var/log/rc.log) — для разбора зависаний
grep -q '^rc_logger="YES"' /etc/rc.conf || sed -i 's/^#\?rc_logger=.*/rc_logger="YES"/' /etc/rc.conf

# часовой пояс (HA тоже Europe/Kyiv); hostname1/timedate1 даёт openrc-settingsd, CHASSIS берёт из /etc/machine-info
ln -sf /usr/share/zoneinfo/Europe/Kyiv /etc/localtime; echo Europe/Kyiv > /etc/timezone
rc-update add openrc-settingsd default >/dev/null 2>&1 || true

# sysctl, dconf-умолчания, сессия Phosh, PAM sshd, elogind sleep — в пакете device-jlinksz-zh960; здесь только пересобрать базу dconf
dconf update 2>/dev/null || true

# ModemManager: модема (CCCI/3G) в Linux нет. Из default убран (выше); NetworkManager всё равно поднимает его через
# D-Bus StartServiceByName (без systemd так делает всегда) — ~7 МБ, модемов не находит; пакет нужен postmarketos-base-ui-gnome.

# apk: единственный рабочий репозиторий — локальное зеркало (mirror.nura.eco с планшета зависает; /root/nura-mirror удалён).
# Новые пакеты из Alpine: apk add --repositories-file /root/alpine-repos ПАКЕТ
[ -f /root/nura-mirror2/armv7/APKINDEX.tar.gz ] && echo /root/nura-mirror2 > /etc/apk/repositories
[ -f /root/alpine-repos ] || printf 'https://cdn.alpinelinux.org/v3.25/main\nhttps://cdn.alpinelinux.org/v3.25/community\n' > /root/alpine-repos
# exFAT (SD-карты и флешки больше 32 ГБ): модуль ядра в дереве модулей, mkfs/fsck — из Alpine
apk info -e exfatprogs >/dev/null 2>&1 || apk add --repositories-file /root/alpine-repos exfatprogs || say "ВНИМАНИЕ: exfatprogs не поставлен"
# ВНИМАНИЕ: tinydm/autologin должны быть в /etc/apk/world явно — раньше их тянул только postmarketos-ui-sway,
# и «apk del postmarketos-ui-sway» снёс бы автозапуск Phosh (случай 2026-12-09)
for p in tinydm tinydm-openrc autologin postmarketos-base-ui-tinydm postmarketos-base-ui-tinydm-openrc; do
	apk info -e $p >/dev/null 2>&1 && ! grep -q "^$p\b" /etc/apk/world && say "ВНИМАНИЕ: $p не в world"
done
say "готово (финал)"
