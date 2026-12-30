# PixelExperience 9 (ветка pie)
ifneq ($(wildcard vendor/aosp/config/common_full_tablet_wifionly.mk),)
TARGET_GAPPS_ARCH := arm
TARGET_BOOT_ANIMATION_RES := 720
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, vendor/aosp/config/common_full_tablet_wifionly.mk)
$(call inherit-product, $(LOCAL_PATH)/device.mk)
PRODUCT_NAME := aosp_zh960
PRODUCT_DEVICE := zh960
PRODUCT_BRAND := Jlinksz
PRODUCT_MODEL := ZH960
PRODUCT_MANUFACTURER := Jlinksz
endif
