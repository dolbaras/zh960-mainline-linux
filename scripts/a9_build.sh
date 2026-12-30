#!/bin/bash
# Сборка Android 9 в chroot: scripts/a9_build.sh <pe|los> [цели...]  (по умолчанию — полный образ: droid)
# Продукт: pe → aosp_zh960-userdebug, los → lineage_zh960-userdebug. Лог: ~/build/zh960/a9/logs/build-<w>.log
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
W=${1:?pe|los}; shift
case $W in pe) P=aosp_zh960-userdebug;; los) P=lineage_zh960-userdebug;; *) exit 2;; esac
T=${*:-droid}
B=$HOME/build/zh960/a9
"$SRC/scripts/a9_link.sh" "$W"
# единый номер сборки (иначе fingerprint system/vendor/ramdisk расходится при частичных сборках → диалог «internal problem»)
BN=${A9_BUILD_NUMBER:-$(cat "$B/$W.buildnum" 2>/dev/null || echo zh960)}
cat >"$B/tmp/build_$W.sh" <<EOS
export LC_ALL=C
export BUILD_NUMBER=$BN
export ALLOW_MISSING_DEPENDENCIES=true
export USE_CCACHE=0
export WITHOUT_CHECK_API=true
cd $B/$W
source build/envsetup.sh >/dev/null 2>&1
lunch $P >/dev/null 2>&1 || { echo LUNCH_FAIL; exit 1; }
nice -n 10 ionice -c2 -n7 make -j\${JOBS:-6} $T
EOS
A9_CWD=$B/$W "$SRC/scripts/a9_env.sh" bash "$B/tmp/build_$W.sh" 2>&1 | tee -a "$B/logs/build-$W.log"
