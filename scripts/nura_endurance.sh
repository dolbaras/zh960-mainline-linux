#!/bin/bash
# Испытание на длительность (PLAN 4.5): раз в час — проверка здоровья планшета, лог в logs/endurance-<время>.log.
# usage: nura_endurance.sh [часов=24]   (запускать отвязанным: setsid nohup scripts/nura_endurance.sh 24 >/dev/null 2>&1 &)
cd "$(dirname "$0")/.." || exit 1
H=${1:-24}; mkdir -p logs; L=logs/endurance-$(date +%Y%m%d-%H%M).log
echo "старт $(date '+%F %T'), $H ч; PID $$" > "$L"
for i in $(seq 0 "$H"); do
	{
		echo "===== $(date '+%F %T') час $i"
		ping -c3 -W2 192.168.1.42 | tail -1
		timeout 180 scripts/nura_healthcheck.sh 2>&1 || echo "!! проверка не прошла (rc=$?)"
		timeout 30 scripts/sh6.sh 'echo "pstore: $(ls /var/log/pstore 2>/dev/null | tr "\n" " ")"; echo "t батареи: $(cat /sys/class/power_supply/battery/temp)"; echo "частота: $(cat /sys/devices/system/cpu/cpufreq/policy0/stats/time_in_state | tr "\n" " ")"' 2>&1
	} >> "$L" 2>&1
	[ "$i" -lt "$H" ] && sleep 3600
done
echo "== конец $(date '+%F %T')" >> "$L"
