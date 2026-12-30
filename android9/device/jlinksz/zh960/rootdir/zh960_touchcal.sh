#!/system/bin/sh
# Матрица калибровки тача (silead, патч 0013), коэффициенты через запятую в десятитысячных.
# Без аргументов (загрузка): persist.zh960.touchcal (его пишет приложение «Калибровка тача»),
#   иначе /hostdata/linux/touch_calib, иначе значение по умолчанию (run3, 83 точки).
# "apply": sys.zh960.touchcal.apply = "<счётчик> <матрица|restore>" — временное применение из приложения.
P=/sys/module/silead/parameters/calib
# параметр-массив при записи меняет только переданные элементы — всегда пишем 12 (аффинные 6 + квадратичные 6)
pad() {
	case $(echo "$1" | tr -cd ',' | wc -c) in
	*5) echo "$1,0,0,0,0,0,0" ;;
	*) echo "$1" ;;
	esac
}
if [ "$1" = apply ]; then
	V=$(getprop sys.zh960.touchcal.apply)
	V=${V#* }
	if [ "$V" != restore ] && [ -n "$V" ]; then
		echo $(pad $V) > $P
		exit 0
	fi
fi
C=$(getprop persist.zh960.touchcal)
# калибровку из приложения отдаём и Linux (общий файл)
[ -n "$C" ] && echo "$C" > /hostdata/linux/touch_calib
[ -n "$C" ] || C=$(cat /hostdata/linux/touch_calib 2>/dev/null)
[ -n "$C" ] || C='10089,110,-93,20,9647,-101'
echo $(pad $C) > $P
