#!/system/bin/sh
# Ограничение заряда — то же, что в Linux (/etc/conf.d/zh960-charge); переопределение: persist.zh960.charge_limit
L=$(getprop persist.zh960.charge_limit)
[ -n "$L" ] || L=$(sed -n 's/^CHARGE_LIMIT=\([0-9]*\).*/\1/p' /hostdata/linux/nura/etc/conf.d/zh960-charge 2>/dev/null)
[ -n "$L" ] || L=100
echo "$L" > /sys/class/power_supply/battery/charge_control_end_threshold
