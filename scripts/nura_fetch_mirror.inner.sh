mkdir -p /mirror/armv7  # запуск: cp этот файл в rootfs/root/fetch.sh; nura_chroot.sh "sh /root/fetch.sh"
cd /mirror/armv7
apk fetch -R -o /mirror/armv7 alpine-base device-jlinksz-zh960 postmarketos-ui-sway 2>&1 | tail -3
ls | wc -l
