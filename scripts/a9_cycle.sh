#!/bin/bash
# Один цикл отладки Android 9 на ZH960 (планшет должен быть в Nura по ssh):
#   пересобрать ramdisk+vendor (pe|los) и ядро → модули → прошивка → залить ramdisk/vendor → режим Android (одноразовый) → reboot.
# Возврат в Nura при неудаче обеспечивает защита загрузки (initramfs/init.c + /data/linux/android_guard, 15 мин).
set -eu
SRC=$(cd "$(dirname "$0")/.." && pwd); cd "$SRC"
W=${1:-pe}; FAST=${2:-}; O=$HOME/build/zh960/a9/$W/out/target/product/zh960
JOBS=3 scripts/a9_build.sh $W ramdisk vendorimage 2>&1 | tail -1 | cut -c1-120
if [ "$FAST" != fast ]; then   # fast: ядро не менялось — только ramdisk/vendor
  nice -n 5 scripts/build_test_boot.sh 2>&1 | tail -1
  scripts/nura_deploy_modules.sh 2>&1 | tail -1 | grep -q "развёрнуты" || { echo "модули не развёрнуты — стоп"; exit 1; }
  scripts/flash_from_linux.sh 2>&1 | tail -1
  for i in $(seq 1 40); do sleep 10; scripts/sh6.sh 'uname -v' 2>/dev/null && break; done
fi
DEST=/data/android; [ "$W" = pe ] || DEST=/data/android-$W
RAW=/tmp/claude-1000/$W-vendor.raw.img
"$HOME/build/zh960/a9/$W/out/host/linux-x86/bin/simg2img" "$O/vendor.img" "$RAW" 2>/dev/null || cp "$O/vendor.img" "$RAW"
for f in "$O/ramdisk.img:ramdisk.img" "$RAW:vendor.img"; do
  src=${f%%:*}; name=${f##*:}
  scripts/sh6.sh "cat > $DEST/$name.part" < "$src"
  [ "$(scripts/sh6.sh "md5sum $DEST/$name.part" | cut -d' ' -f1)" = "$(md5sum "$src" | cut -d' ' -f1)" ] || { echo "md5 не совпал: $name"; exit 1; }
  scripts/sh6.sh "mv $DEST/$name.part $DEST/$name; sync"
done
scripts/a9_deploy_images.sh mode-on $W | tail -1
scripts/sh6.sh 'sync; reboot' || true
echo "reboot: $(date +%T)"
