#!/bin/bash
# Скачивание исходников Android 9 для ZH960: pe (PixelExperience, ветка pie) или los (LineageOS 16.0).
# Деревья — в ~/build/zh960/a9/<pe|los> (путь без пробелов); объекты git переиспользуются из деревьев проекта gta4l (--reference).
# Запуск: setsid nohup scripts/a9_sync.sh pe >/dev/null 2>&1 </dev/null &   (переживает закрытие терминала; маркер <лог>.DONE)
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
W=${1:?pe|los}
B=$HOME/build/zh960/a9
L=$B/logs/sync-$W.log
mkdir -p "$B/$W" "$B/logs"; cd "$B/$W"
case $W in
  pe)  URL=https://github.com/PixelExperience/manifest; BR=pie;          REF=$HOME/build/tab-a7-gta4l/pe11 ;;
  los) URL=https://github.com/LineageOS/android;        BR=lineage-16.0; REF=$HOME/build/tab-a7-gta4l/lineage18 ;;
  *) echo "pe|los"; exit 2 ;;
esac
rm -f "$L.DONE"
{
  echo "=== $(date) init $W ($BR)"
  [ -d .repo ] || repo init -u "$URL" -b "$BR" --reference="$REF" --no-tags --git-lfs 2>&1 || repo init -u "$URL" -b "$BR" --no-tags 2>&1
  # локальный манифест проекта (бэкпорт Mesa 20.3.4/minigbm из Android 11)
  mkdir -p .repo/local_manifests
  cp -f "$SRC/android9/local_manifests/"*.xml .repo/local_manifests/
  for i in 1 2 3 4 5 6; do
    echo "=== $(date) sync попытка $i"
    nice -n 10 ionice -c2 -n7 repo sync -c -j6 --no-tags --no-clone-bundle --force-sync --optimized-fetch --retry-fetches=3 && { echo SYNC_OK; break; }
    sleep 30
  done
} >>"$L" 2>&1
echo "rc=$?" > "$L.DONE"
