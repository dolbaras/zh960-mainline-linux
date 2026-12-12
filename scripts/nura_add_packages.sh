#!/bin/bash
# Добавляет пакеты в РАБОТАЮЩУЮ на планшете Nura из локального мирора ~/build/zh960/nura/rootfs/mirror2 (после nura_fetch: fetch2/fetch3).
# usage: nura_add_packages.sh [--simulate] пакет...
set -e
P=$(cd "$(dirname "$0")/.." && pwd); R=$HOME/build/zh960/nura/rootfs; SH6="$P/scripts/sh6.sh"
SIM=""; [ "$1" = "--simulate" ] && { SIM="--simulate"; shift; }
"$P/scripts/nura_chroot.sh" 'cd /mirror2/armv7 && rm -f APKINDEX.tar.gz && apk index --allow-untrusted -o APKINDEX.tar.gz *.apk 2>&1 | tail -1 && abuild-sign -k /root/.config/abuild/serj-6b1439bc.rsa APKINDEX.tar.gz'
"$SH6" 'mkdir -p /root/nura-mirror2 && rm -rf /root/nura-mirror2/armv7'
tar cf - -C "$R/mirror2" armv7 | "$SH6" 'cd /root/nura-mirror2 && tar xf - && ln -sfn armv7 noarch'
"$SH6" 'cat > /etc/apk/keys/serj-6b1439bc.rsa.pub' < "$R/root/.config/abuild/serj-6b1439bc.rsa.pub"
"$SH6" "apk add $SIM --no-cache --no-network --repositories-file /dev/null --repository /root/nura-mirror2 $* 2>&1 | tail -25"
