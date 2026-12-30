#!/bin/bash
# Копирует дерево устройства проекта (android9/device) в деревья Android 9 (pe|los). Источник правды — репозиторий проекта.
set -eu
SRC=$(cd "$(dirname "$0")/.." && pwd)
for W in ${@:-pe los}; do
  T=$HOME/build/zh960/a9/$W
  [ -d "$T/device" ] || { echo "нет дерева $T"; continue; }
  mkdir -p "$T/device/jlinksz"
  rsync -a --delete "$SRC/android9/device/jlinksz/" "$T/device/jlinksz/"
  echo "device/jlinksz → $T"
  # блобы CONSYS (прошивка WMT, NVRAM, launcher) — не в git: ~/build/zh960/connsys-android (из rootfs Nura)
  if [ -d "$HOME/build/zh960/connsys-android" ]; then
    mkdir -p "$T/device/jlinksz/zh960/connsys_blobs"
    rsync -a --delete "$HOME/build/zh960/connsys-android/" "$T/device/jlinksz/zh960/connsys_blobs/"
  fi
  # исходные замены поверх дерева (android9/overlay/<путь в дереве>), напр. ashmem на memfd
  # Mesa 20.3.4 из Android 11: soong Android 9 не знает свойство visibility
  [ -d "$T/external/mesa3d" ] && find "$T/external/mesa3d" -name '*.bp' -exec sed -i '/^[[:space:]]*visibility:/d' {} +
  # libdrm 2.4.99 из Android 11: свойства/модули, которых нет в soong Android 9
  if [ -d "$T/external/libdrm" ]; then
    find "$T/external/libdrm" -name '*.bp' -exec sed -i -e '/^[[:space:]]*visibility:/d' -e '/^[[:space:]]*recovery_available:/d' -e 's/export_system_include_dirs/export_include_dirs/' {} +
    rm -f "$T/external/libdrm/data/Android.bp"
  fi
  # Mesa: с clang 8 из Android 9 -Werror роняет сборку на сгенерированном flex-коде; убираем -Werror
  [ -f "$T/external/mesa3d/Android.common.mk" ] && sed -i '/^[[:space:]]*-Werror[[:space:]]*\\$/d' "$T/external/mesa3d/Android.common.mk"
  # drm_hwcomposer Android 9 использует DRM_ROTATE_*/DRM_REFLECT_* (старый libdrm); в 2.4.99 это DRM_MODE_* уже в виде масок
  [ -d "$T/external/drm_hwcomposer" ] && sed -i -E 's/1 << DRM_(REFLECT_X|REFLECT_Y|ROTATE_0|ROTATE_90|ROTATE_180|ROTATE_270)/DRM_MODE_\1/g' "$T"/external/drm_hwcomposer/*.cpp
  # ядро 7.4: selinuxfs/checkreqprot только для чтения -> запись не удаётся; init Android 9 считает это фатальным
  [ -f "$T/system/core/init/selinux.cpp" ] && sed -i 's|LOG(FATAL) << "Unable to write to /sys/fs/selinux/checkreqprot: "|LOG(WARNING) << "Unable to write to /sys/fs/selinux/checkreqprot: "|' "$T/system/core/init/selinux.cpp"
  # PE9 жёстко ставит user_variant := user (ro.debuggable=0, adb root недоступен): возвращаем штатное поведение userdebug
  [ -f "$T/build/make/core/main.mk" ] && sed -i 's|^user_variant := user$|user_variant := $(filter user userdebug,$(TARGET_BUILD_VARIANT))|' "$T/build/make/core/main.mk"
  # ядро 7.4 без xt_qtaguid: NMS не включает bandwidth control, NPMS.initService выходит рано и оставляет mUsageStats = null ->
  # NPE в isUidIdle (временный whitelist из AMS) валит system_server. Считаем приложение «не простаивающим».
  NPMS="$T/frameworks/base/services/core/java/com/android/server/net/NetworkPolicyManagerService.java"
  [ -f "$NPMS" ] && ! grep -q ZH960_NPMS "$NPMS" && sed -i 's|^    private boolean isUidIdle(int uid) {$|&\n        if (mUsageStats == null) return false; // ZH960_NPMS|' "$NPMS"
  # minigbm из Android 11: в Android 9 libnativewindow_headers — ndk_headers, а не cc_library_headers
  if [ -d "$T/external/minigbm" ]; then
    sed -i '/"libnativewindow_headers",/d' "$T/external/minigbm/Android.bp"
    # HAL должен лежать в vendor/lib/hw (hw_get_module ищет там), в Android 11 это делает vintf/apex
    grep -q ZH960_HW "$T/external/minigbm/Android.bp" || sed -i '/name: "gralloc.minigbm",/a\    relative_install_path: "hw", /* ZH960_HW */' "$T/external/minigbm/Android.bp"
    # backend для дисплея MT6582 (mt6582-ovl-drm): регистрация в drv.c и Android.bp
    if ! grep -q backend_mt6582 "$T/external/minigbm/drv.c"; then
      sed -i 's|^extern const struct backend backend_udl;|extern const struct backend backend_mt6582;\n&|; s|^\t\t&backend_udl,|\t\t\&backend_mt6582,\n&|' "$T/external/minigbm/drv.c"
      sed -i '0,/"udl.c",/s||"udl.c",\n        "mt6582.c",|' "$T/external/minigbm/Android.bp"
    fi
    # поля gralloc_module_t из Android 10+ и memfd_create (нет в bionic Android 9)
    sed -i '/\.validateBufferSize = NULL,/d; /\.getTransportSize = NULL,/d' "$T/external/minigbm/cros_gralloc/gralloc0/gralloc0.cc"
    grep -q ZH960_MEMFD "$T/external/minigbm/cros_gralloc/cros_gralloc_driver.cc" || sed -i '0,/#include "cros_gralloc_driver.h"/s||#include "cros_gralloc_driver.h"\n/* ZH960_MEMFD: bionic Android 9 без memfd_create */\n#include <sys/syscall.h>\n#include <unistd.h>\nstatic inline int memfd_create(const char *n, unsigned int f) { return syscall(__NR_memfd_create, n, f); }|' "$T/external/minigbm/cros_gralloc/cros_gralloc_driver.cc"
  fi
  # debloat (опыт gta4l): убрать из списков PRODUCT_PACKAGES вендорных деревьев то, что на ZH960 (1 ГБ, Wi-Fi-планшет, нет камеры/модема) бесполезно.
  # LOCAL_OVERRIDES_MODULES в Android 9 работает только для EXECUTABLES, поэтому правим сами списки (только строки вида "    Имя \\")
  DEBLOAT='Turbo|WellbeingPrebuilt|AndroidMigratePrebuilt|GoogleFeedback|Photos|CalendarGooglePrebuilt|Snap|Traceur|FMRadio|Stk|PrintRecommendationService'
  for d in gapps pixelstyle aosp lineage; do
    [ -d "$T/vendor/$d" ] && find "$T/vendor/$d" -maxdepth 2 -name '*.mk' -exec sed -i -E "/^[[:space:]]+($DEBLOAT)[[:space:]]*\\\\[[:space:]]*$/d" {} +
  done
  for f in core.mk generic_no_telephony.mk; do
    [ -f "$T/build/make/target/product/$f" ] && sed -i -E "/^[[:space:]]+(Camera2|PrintRecommendationService|Traceur)[[:space:]]*\\\\[[:space:]]*$/d" "$T/build/make/target/product/$f"
  done
  # seccomp-политики медиа-демонов: ashmem у нас — memfd_create (ядро 7.4 без /dev/ashmem), иначе mediaextractor/mediacodec падают по SIGSYS при открытии любого медиафайла
  for pf in "$T"/frameworks/av/services/media{extractor,codec}/seccomp_policy/*-arm.policy "$T"/hardware/google/av/codec2/hidl/services/seccomp_policy/*-arm.policy; do
    [ -f "$pf" ] || continue
    for sc in memfd_create ftruncate64 fcntl64; do grep -q "^$sc:" "$pf" || echo "$sc: 1" >> "$pf"; done
  done
  # Mesa lima: set_damage_region вызывается с NULL (BACK_LEFT ещё не выделен) -> SIGSEGV в приложениях при eglMakeCurrent (Настройки и др.)
  LR="$T/external/mesa3d/src/gallium/drivers/lima/lima_resource.c"
  [ -f "$LR" ] && ! grep -q ZH960_NULLRES "$LR" && sed -i '/^lima_resource_set_damage_region(/,/^{/ s|^{|{\n   if (!pres) return; /* ZH960_NULLRES */|' "$LR"
  # камера: внешний HAL принимает YUYV от V4L2-драйвера ZH960, лицо камеры back/front
  # reference-ril: AT-команды строго по одной (pthread_cond_wait отпускает s_commandmutex, и RIL_REQUEST_RADIO_POWER
  # во время initializeCallback получал чужой ответ — радио оставалось выключенным)
  AT="$T/hardware/ril/reference-ril/atchannel.c"
  if [ -f "$AT" ] && ! grep -q ZH960_ATSERIAL "$AT"; then
    sed -i -e 's|^static pthread_mutex_t s_commandmutex = PTHREAD_MUTEX_INITIALIZER;|&\nstatic pthread_mutex_t s_serialmutex = PTHREAD_MUTEX_INITIALIZER; /* ZH960_ATSERIAL */|' \
      -e '/^static int at_send_command_full (/,/^}/ { s|^    pthread_mutex_lock(&s_commandmutex);|    pthread_mutex_lock(\&s_serialmutex);\n&|; s|^    pthread_mutex_unlock(&s_commandmutex);|&\n    pthread_mutex_unlock(\&s_serialmutex);| }' \
      -e '/^int at_handshake()/,/^}/ { s|^    pthread_mutex_lock(&s_commandmutex);|    pthread_mutex_lock(\&s_serialmutex);\n&|; s|^    pthread_mutex_unlock(&s_commandmutex);|&\n    pthread_mutex_unlock(\&s_serialmutex);| }' "$AT"
  fi
  # reference-ril: на ответ «+CREG: 2,0» выделялось 2 элемента, а писалось 3 — порча кучи и SIGBUS в rild
  RR="$T/hardware/ril/reference-ril/reference-ril.c"
  [ -f "$RR" ] && ! grep -q ZH960_CREG "$RR" && sed -i 's|resp = (int \*)calloc(commas + 1, sizeof(int));|resp = (int *)calloc(commas + 4, sizeof(int)); /* ZH960_CREG */|' "$RR"
  python3 "$SRC/scripts/a9_patch_camera.py" "$T" || exit 1
  [ -d "$SRC/android9/overlay" ] && rsync -a "$SRC/android9/overlay/" "$T/" && echo "overlay → $T"
done
