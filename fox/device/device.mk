LOCAL_PATH := device/jlinksz/zh960

PRODUCT_CHARACTERISTICS := tablet
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/recovery/root/init.recovery.zh960.rc:$(TARGET_COPY_OUT_RECOVERY)/root/init.recovery.zh960.rc \
    $(LOCAL_PATH)/recovery/root/init.recovery.usb.rc:$(TARGET_COPY_OUT_RECOVERY)/root/init.recovery.usb.rc \
    $(LOCAL_PATH)/recovery/root/system/bin/zh960_touchcal.sh:$(TARGET_COPY_OUT_RECOVERY)/root/system/bin/zh960_touchcal.sh \
    $(LOCAL_PATH)/recovery/root/system/bin/zh960_usb.sh:$(TARGET_COPY_OUT_RECOVERY)/root/system/bin/zh960_usb.sh \
    $(LOCAL_PATH)/recovery/root/ueventd.zh960.rc:$(TARGET_COPY_OUT_RECOVERY)/root/ueventd.zh960.rc
