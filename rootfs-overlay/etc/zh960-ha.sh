#!/bin/sh
# Запуск Home Assistant Core (venv /opt/ha). Перезапускается busybox init (respawn).
export PATH=/opt/ha/bin:/usr/sbin:/usr/bin:/sbin:/bin HOME=/root TZ=UTC
sleep 20   # дать сети и sysinit подняться
exec nice -n 5 /opt/ha/bin/hass -c /root/ha-config --skip-pip
