#!/bin/sh
# Перезапуск графического сеанса; при частых падениях показывает экран статуса вместо цикла перезапусков
START=$(cut -d. -f1 /proc/uptime)
/usr/local/bin/zh960-kiosk.sh >> /tmp/kiosk.log 2>&1
if [ $(( $(cut -d. -f1 /proc/uptime) - START )) -lt 30 ]; then
    timeout 120 /etc/zh960-status.sh
fi
sleep 3
