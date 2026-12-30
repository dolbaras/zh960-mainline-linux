#!/system/bin/sh
# Сон s2idle. Пробуждение даёт модуль zh960-sleep (кнопка питания, зарядка, будильник RTC); без него не отпускаем
# блокировку: разбудить было бы нечем. persist.zh960.sleep=0 — не спать; persist.zh960.sleep_on_charger=1 — спать и на зарядке.
P=/sys/module/zh960_sleep/parameters/allow_on_charger
C=$(getprop persist.zh960.sleep_on_charger)
[ -e $P ] && echo "${C:-0}" > $P
if [ -e $P ] && [ "$(getprop persist.zh960.sleep)" != 0 ]; then
	echo zh960_nosuspend > /sys/power/wake_unlock
else
	echo zh960_nosuspend > /sys/power/wake_lock
fi
