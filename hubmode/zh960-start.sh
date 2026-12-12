#!/system/bin/sh
# Оркестратор режима «хаб» (лежит в /data/linux, правится без перепрошивки). Запускается из init.zh960.rc.
exec > /data/linux/start.log 2>&1
set -x
R=/data/linux/rootfs
export PATH=/system/bin:/system/xbin:/sbin
# 0) режим Android: если есть флаг /data/linux/android_mode — запускаем обычный Android (zygote), Alpine не трогаем
if [ -f /data/linux/android_mode ]; then
    start zygote
    exit 0
fi
# 1) гасим лишнее из Android (фреймворка нет, графика/медиа не нужны)
for s in surfaceflinger bootanim mediaserver audioserver cameraserver drm mediadrm mediacodec mediaextractor netd mdnsd racoon mtpd keystore gatekeeperd installd vold perfprofd; do stop $s; done
# 2) USB-сеть: RNDIS + adb (хост получает 10.55.0.1 по DHCP от планшета)
G=/sys/class/android_usb/android0
echo 0 > $G/enable
echo 02:5a:48:96:00:01 > $G/f_rndis/ethaddr
echo rndis,adb > $G/functions
echo 1 > $G/enable
# 3) chroot-окружение
mount -o bind /dev $R/dev
mount -t proc proc $R/proc
mount -t sysfs sysfs $R/sys
mkdir -p $R/dev/pts $R/run $R/tmp
mount -t devpts devpts $R/dev/pts
mount -t tmpfs tmpfs $R/run
mount -t tmpfs -o mode=1777 tmpfs $R/tmp
mkdir -p $R/android-system $R/android-data
mount -o bind /system $R/android-system
# 4) Wi-Fi: питание connsys + wlan0 (wmt_loader и 6620_launcher уже запущены init)
setprop wlan.driver.status ok
echo 1 > /dev/wmtWifi
# 5) службы Alpine
# конфиг Wi-Fi из Android: свой ctrl_interface, без p2p-хвостов
grep -vE '^[[:space:]]*(disabled=|ctrl_interface|update_config|driver_param|p2p_|external_sim|tdls_|config_methods|device_type|os_version|device_name|manufacturer|model_|serial_number|disable_scan_offload)' /data/linux/wpa_supplicant.conf > $R/etc/wpa_supplicant.conf
sed -i '1i ctrl_interface=/run/wpa_supplicant\nupdate_config=0\ndisable_scan_offload=1' $R/etc/wpa_supplicant.conf
chmod 600 $R/etc/wpa_supplicant.conf
exec chroot $R /bin/sh /etc/zh960-supervisor.sh
