#!/bin/bash
# Сборка пакетов Nura НАТИВНО на планшете (armv7) — когда на ПК недоступен chroot из nura_chroot.sh
# (Ubuntu 24.04 после перезагрузки снова ставит kernel.apparmor_restrict_unprivileged_userns=1 → unshare -Ur запрещён).
# Требуется: планшет в Linux (ssh 10.55.0.2), пакет abuild на планшете (apk add abuild), для ядра — scripts/nura_pack_kernel.sh.
# Подпись — тем же ключом serj-6b1439bc, что и в /etc/apk/keys планшета; закрытый ключ кладётся во временный каталог
# и удаляется после сборки. usage: nura_build_pkgs_on_tablet.sh [--install] [пакеты...]
set -euo pipefail
P=$(cd "$(dirname "$0")/.." && pwd)
R=$HOME/build/zh960/nura/rootfs; D=$HOME/build/zh960/nura/dist; SH6="$P/scripts/sh6.sh"
INSTALL=0; [ "${1:-}" = "--install" ] && { INSTALL=1; shift; }
PKGS=${*:-"device-jlinksz-zh960"}
KEY=serj-6b1439bc.rsa
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/aports" "$T/bin" "$T/key"
for p in $PKGS; do cp -r "$P/nura/aports/$p" "$T/aports/$p"; done
if [ -d "$T/aports/linux-nura-mediatek-mt6582" ]; then
	mkdir -p "$T/aports/linux-nura-mediatek-mt6582/stage"
	tar xzf "$D"/linux-nura-mediatek-mt6582-*.tar.gz -C "$T/aports/linux-nura-mediatek-mt6582/stage"
fi
cp "$R"/usr/bin/devicepkg_build "$R"/usr/bin/devicepkg_package "$R"/usr/bin/devicepkg_subpackage_kernel "$T/bin/"
cp "$R/root/.config/abuild/$KEY" "$R/root/.config/abuild/$KEY.pub" "$T/key/"
"$SH6" 'rm -rf /root/pkgbuild && mkdir -p /root/pkgbuild'
tar cf - -C "$T" aports bin key | "$SH6" 'tar xf - -C /root/pkgbuild'
# abuild -F: от root; makedepends не ставим (-d), devicepkg-dev подменяется скриптами из bin/
"$SH6" "set -e; cd /root/pkgbuild; chmod 600 key/$KEY
	printf 'PACKAGER_PRIVKEY=/root/pkgbuild/key/$KEY\nREPODEST=/root/pkgbuild/out\nPACKAGER=zh960\n' > abuild.conf
	for p in $PKGS; do
		echo \"=== \$p\"
		( cd aports/\$p && PATH=/root/pkgbuild/bin:\$PATH ABUILD_USERCONF=/root/pkgbuild/abuild.conf abuild -F checksum >/dev/null && \
		  PATH=/root/pkgbuild/bin:\$PATH ABUILD_USERCONF=/root/pkgbuild/abuild.conf abuild -F -d -P /root/pkgbuild/out 2>&1 | tail -4 )
	done
	rm -rf key; find out -name '*.apk' | sort"
mkdir -p "$P/nura/packages"
"$SH6" 'cd /root/pkgbuild/out && tar cf - $(find . -name "*.apk")' | tar xf - -C "$P/nura/packages"
echo "пакеты скопированы в nura/packages/"
if [ $INSTALL = 1 ]; then
	"$SH6" 'cd /root/pkgbuild/out && apk add --no-network $(find . -name "*.apk") 2>&1 | tail -8'
fi
