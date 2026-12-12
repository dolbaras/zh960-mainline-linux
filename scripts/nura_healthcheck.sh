#!/bin/bash
# Проверка здоровья Nura на планшете (по ssh): службы, сеть, HA, звук, память, ошибки ядра. usage: nura_healthcheck.sh
cd "$(dirname "$0")/.."
cat > /tmp/nura_hc.$$.sh <<'REMOTE'
echo "== uptime: $(cut -d' ' -f1 /proc/uptime) с; $(uname -r); дата $(date '+%F %T %Z')"
echo "== службы (не started):"; rc-status -a 2>/dev/null | grep -E "crashed|stopped|starting|failed" | grep -vE "procfs|binfmt|user |termencoding|consolefont|firstboot|hwclock|hwdrivers|killprocs|systemd-tmpfiles-clean|savecache|mount-ro|swap " || echo "  нет"
echo "== сеть:"; nmcli -t -f NAME,DEVICE,STATE con show --active 2>/dev/null | head -3; ip -4 -o addr show wlan0 usb0 2>/dev/null | awk '{print "  "$2,$4}'
echo "== HA:"; /opt/ha/bin/python3 - <<'PY'
import urllib.request
try: print("  http://127.0.0.1:8123 ->", urllib.request.urlopen("http://127.0.0.1:8123/", timeout=20).status)
except Exception as e: print("  HA:", e)
PY
pgrep -x mosquitto >/dev/null && echo "  mosquitto: да" || echo "  mosquitto: НЕТ"; pgrep -f zh960-sensors >/dev/null && echo "  zh960-sensors: да" || echo "  zh960-sensors: НЕТ"
echo "== сессия Phosh: phoc=$(pgrep -x phoc | wc -l) phosh=$(pgrep -x phosh | wc -l) (ожидается 1 и 1)"
echo "== звук:"; cat /proc/asound/cards 2>/dev/null | head -2; 
echo "== кнопки:"; for d in /sys/class/input/event*; do echo "  $(cat $d/device/name)"; done
echo "== батарея:"; for f in status capacity voltage_now current_now; do echo "  $f=$(cat /sys/class/power_supply/battery/$f 2>/dev/null)"; done
echo "== память:"; grep -E "MemAvailable|SwapFree" /proc/meminfo | sed 's/^/  /'; echo "  loadavg $(cut -d' ' -f1-3 /proc/loadavg)"
echo "== ядро (ошибки/предупреждения):"; dmesg | grep -E "Oops|BUG:|Unable to handle|page allocation failure|soft lockup|hung task|rcu.*stall|Call trace" | head -5 || true; echo "  (конец списка)"
echo "== подсветка: $(cat /sys/class/backlight/lcd-backlight/brightness)/255 bl_power=$(cat /sys/class/backlight/lcd-backlight/bl_power) (0 = вкл)"
echo "== таймер: $(cat /sys/devices/system/clocksource/clocksource0/current_clocksource) (ожидается arch_sys_counter)"
echo "== RTC: $(cat /sys/class/rtc/rtc0/date) $(cat /sys/class/rtc/rtc0/time) UTC; система $(date -u '+%F %T') UTC"
echo "== apk (только проверка): $(apk fix --simulate --no-network 2>&1 | tail -1)"
echo "== время: chrony: $(chronyc tracking 2>/dev/null | awk '/Leap status/{print $4}')"
REMOTE
scripts/sh6.sh 'sh' < /tmp/nura_hc.$$.sh; rm -f /tmp/nura_hc.$$.sh
