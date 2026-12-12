#!/bin/sh
# Графический сеанс: udev (для libinput) + sway на DRM simpledrm (/dev/dri/card0), без GPU (pixman)
mkdir -p /run/user/0 && chmod 700 /run/user/0
export XDG_RUNTIME_DIR=/run/user/0 HOME=/root
export WLR_RENDERER=pixman WLR_NO_HARDWARE_CURSORS=1 LIBSEAT_BACKEND=seatd WLR_DRM_DEVICES=/dev/dri/card0
export XKB_DEFAULT_LAYOUT=us,ru XKB_DEFAULT_OPTIONS=grp:alt_shift_toggle
if ! pgrep -x udevd >/dev/null; then
    udevd --daemon
    udevadm trigger --action=add
    udevadm settle --timeout=10
fi
pgrep -x seatd >/dev/null || seatd -g video >/dev/null 2>&1 &
while [ ! -e /dev/dri/card0 ]; do sleep 1; done
[ -d /dev/shm ] && mountpoint -q /dev/shm || { mkdir -p /dev/shm; mount -t tmpfs -o mode=1777 tmpfs /dev/shm; }
exec dbus-run-session -- sway -c /etc/sway/zh960-kiosk.conf
