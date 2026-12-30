#!/bin/bash
# Ставит на планшет (Linux) файлы GPS-движка в /var/lib/zh960-gps/root и включает службу zh960-gps.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
D=$HERE/nura/aports/device-jlinksz-zh960
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
"$HERE/scripts/zh960_gps_files.sh" "$TMP/root"
put() { "$HERE/scripts/sh6.sh" "cat > $2.new && chmod $3 $2.new && mv $2.new $2" < "$1"; }
tar -C "$TMP/root" -czf - system | "$HERE/scripts/sh6.sh" 'mkdir -p /var/lib/zh960-gps/root && tar -C /var/lib/zh960-gps/root -xzf -'
put "$D/zh960-gps" /usr/bin/zh960-gps 755
put "$D/zh960-gps.initd" /etc/init.d/zh960-gps 755
"$HERE/scripts/sh6.sh" 'mkdir -p /etc/geoclue/conf.d' </dev/null
put "$D/geoclue-zh960-gps.conf" /etc/geoclue/conf.d/90-zh960-gps.conf 644
"$HERE/scripts/sh6.sh" 'rc-update add zh960-gps default; rc-service zh960-gps restart' </dev/null
