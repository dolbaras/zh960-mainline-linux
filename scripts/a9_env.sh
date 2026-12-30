#!/bin/bash
# Вход в сборочное окружение Ubuntu 18.04 (без root и без docker: bwrap + пользовательское пространство имён).
# Android 9 (Pie) плохо собирается на хосте Ubuntu 24.04 (нет python2, libtinfo5, старые prebuilt-инструменты) — собираем в 18.04.
#   a9_env.sh [-r] [команда…]   -r: внутри «root» (для apt), иначе обычный пользователь с тем же uid, что и на хосте
# Каталоги ~/build/zh960/a9 (деревья, ccache, tmp) видны внутри по тому же пути.
set -u
B=$HOME/build/zh960/a9; CH=$B/chroot18
UIDM=$(id -u); GIDM=$(id -g); ROOT=0
[ "${1:-}" = "-r" ] && { ROOT=1; shift; }
mkdir -p "$B/tmp" "$B/ccache"
[ -s "$CH/etc/resolv.conf" ] && ! [ -L "$CH/etc/resolv.conf" ] || { rm -f "$CH/etc/resolv.conf"; grep -v '^#' /run/systemd/resolve/resolv.conf > "$CH/etc/resolv.conf" 2>/dev/null || echo "nameserver 1.1.1.1" > "$CH/etc/resolv.conf"; }
if [ $ROOT = 1 ]; then U=(--uid 0 --gid 0); else U=(--uid "$UIDM" --gid "$GIDM"); fi
grep -q "^builder:" "$CH/etc/passwd" || { echo "builder:x:$UIDM:$GIDM:builder:/home/builder:/bin/bash" >> "$CH/etc/passwd"; echo "builder:x:$GIDM:" >> "$CH/etc/group"; }
mkdir -p "$CH/home/builder" "$CH$B"
exec bwrap --unshare-user "${U[@]}" --bind "$CH" / --dev-bind /dev /dev --proc /proc --ro-bind /sys /sys \
  --bind "$B/tmp" /tmp --bind "$B" "$B" --bind "$HOME/.gitconfig" /home/builder/.gitconfig \
  --setenv HOME /home/builder --setenv USER builder --setenv LANG C.UTF-8 --setenv TMPDIR /tmp \
  --setenv PATH /usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin --chdir "${A9_CWD:-$B}" "${@:-/bin/bash}"
