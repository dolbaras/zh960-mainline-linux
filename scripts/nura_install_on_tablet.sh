#!/bin/bash
# Ставит Nura на планшет из локального мирора (планшет не достаёт до mirror.nura.eco). Требует: Linux на планшете запущен, ssh работает.
# 1) мирор: scripts/nura_chroot.sh 'sh /root/fetch.sh' (см. nura_fetch_mirror.inner.sh), затем индекс (ниже); 2) передача по USB; 3) apk --root /data/linux/nura add ...
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
R=$HOME/build/zh960/nura/rootfs
SH6="$P/scripts/sh6.sh"
UI=${UI:-postmarketos-ui-sway}
"$P/scripts/nura_chroot.sh" 'cd /mirror/armv7 && rm -f APKINDEX.tar.gz && apk index --allow-untrusted -o APKINDEX.tar.gz *.apk 2>&1 | tail -1 && abuild-sign -k /root/.config/abuild/serj-6b1439bc.rsa APKINDEX.tar.gz'
KEY=$R/root/.config/abuild/serj-6b1439bc.rsa.pub
"$SH6" 'mkdir -p /root/nura-mirror && rm -rf /root/nura-mirror/armv7'
tar cf - -C "$R/mirror" armv7 | "$SH6" 'cd /root/nura-mirror && tar xf -'
"$SH6" 'cat > /root/nura-key.pub' < "$KEY"
cat > /tmp/nura-inst.$$.sh <<EOS
cp /root/nura-key.pub /etc/apk/keys/serj-6b1439bc.rsa.pub
mkdir -p /data/linux/nura/etc/apk/keys
cp /etc/apk/keys/* /data/linux/nura/etc/apk/keys/
ln -sfn armv7 /root/nura-mirror/noarch   # apk ищет noarch-пакеты в <репо>/noarch
echo /root/nura-mirror > /data/linux/nura/etc/apk/repositories
nohup apk --root /data/linux/nura --initdb --no-cache --keys-dir /etc/apk/keys add alpine-base device-jlinksz-zh960 $UI > /root/nura-install.log 2>&1 &
EOS
"$SH6" 'sh -s' < /tmp/nura-inst.$$.sh; rm -f /tmp/nura-inst.$$.sh
echo "установка запущена на планшете: tail /root/nura-install.log"
