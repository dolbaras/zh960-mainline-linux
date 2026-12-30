$(call inherit-product, $(SRC_TARGET_DIR)/product/go_defaults.mk)

DEVICE_PATH := device/jlinksz/zh960
DEVICE_PACKAGE_OVERLAYS += $(DEVICE_PATH)/overlay
PRODUCT_AAPT_CONFIG := normal large
PRODUCT_AAPT_PREF_CONFIG := mdpi
PRODUCT_CHARACTERISTICS := tablet,nosdcard

PRODUCT_COPY_FILES += \
    external/wpa_supplicant_8/wpa_supplicant/wpa_supplicant_template.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf \
    $(DEVICE_PATH)/configs/wpa_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant_overlay.conf \
    $(DEVICE_PATH)/configs/p2p_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/p2p_supplicant_overlay.conf

PRODUCT_COPY_FILES += \
    $(DEVICE_PATH)/rootdir/zh960_nura.sh:$(TARGET_COPY_OUT_VENDOR)/bin/zh960_nura.sh \
    $(DEVICE_PATH)/rootdir/zh960_sleep.sh:$(TARGET_COPY_OUT_VENDOR)/bin/zh960_sleep.sh \
    $(DEVICE_PATH)/rootdir/zh960_charge.sh:$(TARGET_COPY_OUT_VENDOR)/bin/zh960_charge.sh \
    $(DEVICE_PATH)/rootdir/zh960_alive.sh:$(TARGET_COPY_OUT_VENDOR)/bin/zh960_alive.sh \
    $(DEVICE_PATH)/rootdir/zh960_touchcal.sh:$(TARGET_COPY_OUT_VENDOR)/bin/zh960_touchcal.sh \
    $(DEVICE_PATH)/rootdir/init.zh960.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.zh960.rc \
    $(DEVICE_PATH)/rootdir/ueventd.zh960.rc:$(TARGET_COPY_OUT_VENDOR)/ueventd.rc \
    $(DEVICE_PATH)/rootdir/fstab.zh960:root/fstab.zh960 \
    $(DEVICE_PATH)/rootdir/ueventd.zh960.rc:root/ueventd.zh960.rc \
    $(DEVICE_PATH)/rootdir/fstab.zh960:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.zh960 \
    $(DEVICE_PATH)/configs/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    $(DEVICE_PATH)/configs/media_profiles_V1_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_profiles_V1_0.xml \
    $(DEVICE_PATH)/configs/external_camera_config.xml:$(TARGET_COPY_OUT_VENDOR)/etc/external_camera_config.xml \
    $(DEVICE_PATH)/configs/media_codecs.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs.xml \
    frameworks/av/services/audiopolicy/config/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_audio.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_audio.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_telephony.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_telephony.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_video.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_video.xml \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.bluetooth.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.touchscreen.multitouch.xml \
    frameworks/native/data/etc/android.hardware.sensor.accelerometer.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.accelerometer.xml \
    frameworks/native/data/etc/android.hardware.usb.host.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.host.xml \
    frameworks/native/data/etc/android.hardware.usb.accessory.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.usb.accessory.xml \
    frameworks/native/data/etc/android.hardware.camera.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.xml \
    frameworks/native/data/etc/android.hardware.camera.front.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.camera.front.xml \
    frameworks/native/data/etc/android.hardware.location.gps.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.location.gps.xml \
    $(DEVICE_PATH)/permissions/zh960_core_hardware.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/zh960_core_hardware.xml

# CONSYS (Wi-Fi/BT): прошивка WMT, NVRAM и launcher кладёт a9_link.sh из ~/build/zh960/connsys-android (блобы, не в git).
# Драйвер WMT читает /system/etc/firmware/*, NVRAM — /etc/firmware/nvram/*, RAM-код Wi-Fi — через request_firmware.
CONSYS_BLOBS := $(DEVICE_PATH)/connsys_blobs
ifneq ($(wildcard $(CONSYS_BLOBS)/mtk_stp_launcher),)
PRODUCT_COPY_FILES += \
    $(CONSYS_BLOBS)/mtk_stp_launcher:$(TARGET_COPY_OUT_VENDOR)/bin/mtk_stp_launcher \
    $(foreach f,$(wildcard $(CONSYS_BLOBS)/sysfw/*.bin $(CONSYS_BLOBS)/sysfw/*.cfg),$(f):$(TARGET_COPY_OUT_SYSTEM)/etc/firmware/$(notdir $(f))) \
    $(foreach f,$(wildcard $(CONSYS_BLOBS)/sysfw/nvram/*),$(f):$(TARGET_COPY_OUT_SYSTEM)/etc/firmware/nvram/$(notdir $(f))) \
    $(foreach f,$(wildcard $(CONSYS_BLOBS)/vendfw/*),$(f):$(TARGET_COPY_OUT_VENDOR)/firmware/$(notdir $(f)))
endif

# Графика и HAL на стандартных интерфейсах (минимум для SurfaceFlinger)
PRODUCT_PACKAGES += \
    Zh960TouchCal \
    Zh960Bench \
    Zh960GpsTest \
    Zh960FmRadio \
    android.hardware.gnss@1.0-impl android.hardware.gnss@1.0-service gps.zh960 \
    android.hardware.graphics.allocator@2.0-impl \
    android.hardware.graphics.allocator@2.0-service \
    android.hardware.graphics.mapper@2.0-impl \
    android.hardware.graphics.composer@2.1-impl \
    android.hardware.graphics.composer@2.1-service \
    hwcomposer.drm \
    gralloc.minigbm \
    libGLES_mesa \
    android.hardware.audio@2.0-impl \
    android.hardware.audio.effect@2.0-impl \
    android.hardware.audio@2.0-service \
    audio.primary.zh960 \
    audio.a2dp.default audio.usb.default audio.r_submix.default \
    android.hardware.light@2.0-impl android.hardware.light@2.0-service \
    android.hardware.power@1.0-impl android.hardware.power@1.0-service \
    android.hardware.health@2.0-impl android.hardware.health@2.0-service \
    android.hardware.sensors@1.0-impl android.hardware.sensors@1.0-service sensors.zh960 lights.zh960 \
    android.hardware.usb@1.0-service \
    android.hardware.keymaster@3.0-impl android.hardware.keymaster@3.0-service \
    android.hardware.drm@1.0-impl android.hardware.drm@1.0-service \
    android.hardware.bluetooth@1.0-impl android.hardware.bluetooth@1.0-service libbt-vendor \
    android.hardware.wifi@1.0-service \
    wpa_supplicant wpa_supplicant.conf hostapd \
    libtinyalsa tinymix tinyplay tinycap \
    e2fsck tune2fs resize2fs \
    libmemfd \
    android.hardware.camera.provider@2.4-impl android.hardware.camera.provider@2.4-external-service camera.device@3.4-external-impl Camera2

# Опорные свойства
PRODUCT_PROPERTY_OVERRIDES += \
    ro.hardware.egl=mesa \
    ro.hardware.gralloc=minigbm \
    ro.hardware.hwcomposer=drm \
    ro.hardware.gps=zh960 \
    ro.sf.lcd_density=213 \
    persist.sys.usb.config=adb \
    ro.adb.secure=0 \
    debug.sf.nobootanimation=0 \
    ro.config.low_ram=true \
    ro.sys.sdcardfs=false \
    ro.bt.bdaddr_path=/bdaddr

# Модем MT6582 (2G): универсальный AOSP reference-ril поверх AT-порта /dev/wwan0at0. Звука звонков нет,
# поэтому voice_capable=false (overlay); SMS работают. Мобильного интернета пока нет (нужен ccmni).
PRODUCT_PACKAGES += \
    rild \
    libreference-ril \
    CarrierConfig \
    messaging
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.telephony.gsm.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.telephony.gsm.xml
PRODUCT_PROPERTY_OVERRIDES += \
    ro.telephony.default_network=1 \
    keyguard.no_require_sim=true

# Mesa 20.3.4 (бэкпорт из Android 11) собирается через Android.mk внутри soong-namespace
PRODUCT_SOONG_NAMESPACES += external/mesa3d

# профиль загрузочного образа не нужен (и ломается при пустом DEXPREOPT_BOOT_JARS_MODULES в этой конфигурации)
PRODUCT_USE_PROFILE_FOR_BOOT_IMAGE := false
