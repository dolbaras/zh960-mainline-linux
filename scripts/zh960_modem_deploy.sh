#!/bin/bash
# Ставит модем на планшет (Linux): модули (zh960_ccci, wwan), прошивку, файловый сервер с NVRAM и
# службу zh960-modem. Модули должны быть собраны из того же дерева, что и образ ядра.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
D=$HERE/nura/aports/device-jlinksz-zh960
B=$HOME/build/zh960
SH6=$HERE/scripts/sh6.sh
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
"$HERE/scripts/build_modem.sh" >/dev/null
"$HERE/scripts/zh960_modem_files.sh" "$TMP/root"
debugfs -R "dump /etc/firmware/modem_1_2g_n.img $TMP/modem_1_2g_n.img" "$HERE/backup/parts/android.img" >/dev/null 2>&1
rm -rf "$TMP/root/system/etc"	# прошивка лежит в /etc/firmware, в chroot не нужна
cp "$B/modem-build/zh960_ccci.ko" "$B/linux/drivers/net/wwan/wwan.ko" "$TMP/"
(cd "$TMP" && tar -czf all.tgz zh960_ccci.ko wwan.ko modem_1_2g_n.img root)
M=$(md5sum "$TMP/all.tgz" | cut -d' ' -f1)
"$SH6" 'cat > /root/modem-all.tgz' < "$TMP/all.tgz"
"$SH6" "set -e; [ \$(md5sum /root/modem-all.tgz | cut -c1-32) = $M ]
rm -rf /root/modem-new; mkdir -p /root/modem-new; tar -C /root/modem-new -xzf /root/modem-all.tgz
R=/lib/modules/\$(uname -r)/extra; mkdir -p \$R; cp /root/modem-new/*.ko \$R/; depmod
cp /root/modem-new/modem_1_2g_n.img /etc/firmware/
mkdir -p /var/lib/zh960-modem/root; chmod 700 /var/lib/zh960-modem
# NVRAM и protect_* модем изменяет сам: уже имеющиеся не перезаписываем
cd /root/modem-new/root; cp -a system /var/lib/zh960-modem/root/
for x in data protect_f protect_s; do [ -e /var/lib/zh960-modem/root/\$x ] || cp -a \$x /var/lib/zh960-modem/root/; done
mkdir -p /var/lib/zh960-modem/root/dev /var/lib/zh960-modem/root/proc
rm -rf /root/modem-new /root/modem-all.tgz; sync" </dev/null
put() { "$SH6" "cat > $2.new && chmod $3 $2.new && mv $2.new $2" < "$1"; }
put "$D/zh960-modem" /usr/bin/zh960-modem 755
put "$D/zh960-modem.initd" /etc/init.d/zh960-modem 755
"$SH6" 'rc-update add zh960-modem default; sync' </dev/null
echo "готово; служба стартует после перезагрузки (или rc-service zh960-modem start)"
