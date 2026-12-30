#!/system/bin/sh
C=$(cat /hostdata/linux/touch_calib 2>/dev/null)
[ -n "$C" ] || C='10089,110,-93,20,9647,-101'
echo $C > /sys/module/silead/parameters/calib
