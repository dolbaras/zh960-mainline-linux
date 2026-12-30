# ZH960 (MT6582, 1 ГБ ОЗУ): Android 9 на mainline-ядре 7.4 (docs/ANDROID9.md).
# Ядро, DTB и initramfs-загрузчик — из проекта zh960 (scripts/build_test_boot.sh), не из дерева Android.
DEVICE_PATH := device/jlinksz/zh960

TARGET_ARCH := arm
TARGET_ARCH_VARIANT := armv7-a-neon
TARGET_CPU_ABI := armeabi-v7a
TARGET_CPU_ABI2 := armeabi
TARGET_CPU_VARIANT := cortex-a7
TARGET_CPU_SMP := true
TARGET_BOARD_PLATFORM := mt6582
TARGET_BOOTLOADER_BOARD_NAME := zh960
TARGET_NO_BOOTLOADER := true
DEVICE_MANIFEST_FILE := device/jlinksz/zh960/manifest.xml
TARGET_NO_RADIOIMAGE := true
# ядро 7.4: только Rust binder, протокол 8 (64-битные binder_size_t); без этого libbinder (протокол 7) не открывается
TARGET_USES_64_BIT_BINDER := true

# Ядро: готовое (образ Nura/Android общий), сборка из исходников Android не нужна
TARGET_NO_KERNEL := true
BOARD_KERNEL_CMDLINE := console=tty0 androidboot.hardware=zh960 androidboot.selinux=permissive
BOARD_BUILD_SYSTEM_ROOT_IMAGE := false

# Образы лежат файлами на разделе данных; размеры — с запасом под GApps-lite, потом ужмём
TARGET_USERIMAGES_USE_EXT4 := true
BOARD_FLASH_BLOCK_SIZE := 4096
BOARD_SYSTEMIMAGE_PARTITION_SIZE := 1610612736
BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_PARTITION_SIZE := 268435456
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
TARGET_COPY_OUT_VENDOR := vendor
BOARD_USERDATAIMAGE_PARTITION_SIZE := 4294967296
BOARD_USERDATAIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_CACHEIMAGE_PARTITION_SIZE := 134217728
BOARD_CACHEIMAGE_FILE_SYSTEM_TYPE := ext4

# Графика: открытый стек Mesa (lima) + drm_hwcomposer + minigbm
BOARD_GPU_DRIVERS := lima kmsro swrast
BOARD_USES_DRM_HWCOMPOSER := true
TARGET_USES_HWC2 := true
USE_OPENGL_RENDERER := true
BOARD_USE_VNDK_HWC := false
NUM_FRAMEBUFFER_SURFACE_BUFFERS := 3
TARGET_SCREEN_DENSITY := 213

# Связь: Wi-Fi через wpa_supplicant/nl80211 (wlan_gen2), Bluetooth через /dev/stpbt -> vhci
BOARD_WLAN_DEVICE := wlan_gen2
WPA_SUPPLICANT_VERSION := VER_0_8_X
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
BOARD_HOSTAPD_DRIVER := NL80211
BOARD_HAVE_BLUETOOTH := true

# SELinux: сначала permissive, политику дорабатываем по avc из logcat
BOARD_SEPOLICY_DIRS += $(DEVICE_PATH)/sepolicy

# Android Go (1 ГБ): без dex2oat-предкомпиляции лишнего
WITH_DEXPREOPT := true
DONT_DEXPREOPT_PREBUILTS := true

# Mesa 20.3.4 (Android.mk) ожидает $(M4) для flex/bison; в Android 9 переменной нет
M4 := /usr/bin/m4

# Аудио: XML-конфигурация политики (/vendor/etc/audio_policy_configuration.xml); без флага audioserver берёт встроенную по умолчанию (44,1 кГц, микрофон 8 кГц)
USE_XML_AUDIO_POLICY_CONF := 1
