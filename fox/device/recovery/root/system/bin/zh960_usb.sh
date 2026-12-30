#!/system/bin/sh
# Сторож USB-гаджета: TWRP при старте ставит sys.usb.config=none (отвязывает UDC, останавливает adbd), а возврат в наших условиях
# не срабатывает. Каждые 5 с проверяем UDC и при необходимости поднимаем adbd, связываем FunctionFS+ECM и ставим адрес usb0.
G=/config/usb_gadget/g1
L=/hostdata/linux/fox_usb.log
U=$(ls /sys/class/udc | head -n 1)
# сторож связи (initramfs/init.c): при флаге android_watch метка android_alive обновляется только пока пингуется ПК/роутер;
# метка старше 300 с -> WDT -> сброс -> Nura. Первая метка ставится сразу: если USB так и не поднимется, планшет вернётся сам.
alive() {
	[ -e /hostdata/linux/android_watch ] || { cut -d. -f1 /proc/uptime > /hostdata/linux/android_alive; return; }
	for h in 10.55.0.1 10.55.0.10 192.168.1.1; do
		ping -c1 -W2 $h >/dev/null 2>&1 && { cut -d. -f1 /proc/uptime > /hostdata/linux/android_alive; return; }
	done
}
[ -e /hostdata/linux/android_watch ] && cut -d. -f1 /proc/uptime > /hostdata/linux/android_alive
kl() { echo "zh960_usb: $*" > /dev/kmsg 2>/dev/null; }
# консоль ядра не должна печатать avc-спам поверх экрана Fox
echo "1 1 1 1" > /proc/sys/kernel/printk 2>/dev/null
for v in /sys/class/vtconsole/vtcon*; do grep -q "frame buffer" $v/name 2>/dev/null && echo 0 > $v/bind 2>/dev/null; done
kl "сторож запущен, UDC=$U"
while :; do
	alive
	CUR=$(cat $G/UDC 2>/dev/null)
	ADB=$(getprop init.svc.adbd)
	if [ -z "$CUR" ] || [ "$CUR" = none ] || [ "$ADB" != running ]; then
		# TWRP: sys.usb.config=none убивает adbd, а 'write UDC none' не отвязывает UDC -> гаджет «висит» без функций; пересобираем
		kl "UDC='$CUR' adbd=$ADB, поднимаю гаджет ($U)"
		echo "$(cut -d. -f1 /proc/uptime) UDC='$CUR' adbd=$ADB, поднимаю гаджет ($U)" >> $L
		echo "" > $G/UDC 2>/dev/null
		[ "$ADB" = running ] || setprop ctl.start adbd
		sleep 3
		[ -e $G/configs/b.1/f1 ] || ln -s $G/functions/ffs.adb $G/configs/b.1/f1
		[ -e $G/configs/b.1/f2 ] || ln -s $G/functions/ecm.usb0 $G/configs/b.1/f2
		echo $U > $G/UDC 2>> $L
		kl "UDC теперь '$(cat $G/UDC 2>/dev/null)'"
		sleep 2
	fi
	if [ -d /sys/class/net/usb0 ] && ! ifconfig usb0 2>/dev/null | grep -q "10.55.0.2"; then
		ifconfig usb0 10.55.0.2 netmask 255.255.255.0 up 2>> $L
	fi
	sleep 5
done
