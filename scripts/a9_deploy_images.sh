#!/bin/bash
# Кладёт образы Android 9 на планшет в /data/android (userdata-раздел Nura) и включает/выключает режим Android.
#   scripts/a9_deploy_images.sh <pe|los>        — скопировать образы (system, vendor, ramdisk; userdata/cache создаются пустыми)
#   scripts/a9_deploy_images.sh mode-on|mode-off — флаг /data/linux/android_mode (следующая загрузка попадёт в Android)
# Образы собираются в ~/build/zh960/a9/<w>/out/target/product/zh960/. Нужен ssh (scripts/sh6.sh).
set -eu
SRC=$(cd "$(dirname "$0")/.." && pwd)
case ${1:?pe|los|mode-on|mode-off} in
  mode-on)  # mode-on [pe|los]: какой вариант грузить (los -> /data/android-los); pe — каталог /data/android
            F=${2:-pe}; if [ "$F" = pe ]; then FC='rm -f /data/linux/android_flavor'; else FC="echo $F > /data/linux/android_flavor"; fi
            "$SRC/scripts/sh6.sh" "$FC; touch /data/linux/android_mode; sync; ls -la /data/linux/android_mode"; exit ;;
  mode-off) "$SRC/scripts/sh6.sh" 'rm -f /data/linux/android_mode; sync; echo off'; exit ;;
esac
W=$1; DEST=/data/android; [ "$W" = pe ] || DEST=/data/android-$W
O=$HOME/build/zh960/a9/$W/out/target/product/zh960
for f in system.img vendor.img ramdisk.img; do [ -f "$O/$f" ] || { echo "нет $O/$f"; exit 1; }; done
KEY=$HOME/build/zh960/ssh/id_ed25519
"$SRC/scripts/sh6.sh" "mkdir -p $DEST; df -h /data | tail -1"
# system/vendor могут быть sparse — в raw (simg2img из дерева сборки); ramdisk — как есть
put() { # файл-источник  имя на планшете
  local src=$1 name=$2 sum
  sum=$(md5sum "$src" | cut -d' ' -f1)
  echo "-> $name ($(stat -c %s "$src") байт)"
  "$SRC/scripts/sh6.sh" "cat > $DEST/$name.part" < "$src"
  [ "$("$SRC/scripts/sh6.sh" "md5sum $DEST/$name.part" | cut -d' ' -f1)" = "$sum" ] || { echo "md5 не совпал: $name"; exit 1; }
  "$SRC/scripts/sh6.sh" "mv $DEST/$name.part $DEST/$name; sync"
}
for f in system vendor; do
  RAW=$O/$f.img
  if file "$RAW" | grep -q "Android sparse"; then
    RAW=/tmp/claude-1000/$W-$f.raw.img
    "$HOME/build/zh960/a9/$W/out/host/linux-x86/bin/simg2img" "$O/$f.img" "$RAW"
  fi
  put "$RAW" $f.img
done
put "$O/ramdisk.img" ramdisk.img
# пустые userdata (ext4, 4 ГБ разреженно) и cache (128 МБ) создаются на планшете, если их ещё нет
"$SRC/scripts/sh6.sh" "cd $DEST
[ -f userdata.img ] || { truncate -s 4G userdata.img && mke2fs -t ext4 -q userdata.img; }
[ -f cache.img ] || { truncate -s 128M cache.img && mke2fs -t ext4 -q cache.img; }
ls -la $DEST; df -h /data | tail -1"
echo "готово; включить режим: scripts/a9_deploy_images.sh mode-on [pe|los], затем перезагрузка (reboot)"
