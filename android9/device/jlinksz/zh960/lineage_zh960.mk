# LineageOS 16.0
ifneq ($(wildcard vendor/lineage/config/common_full_tablet_wifionly.mk),)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, vendor/lineage/config/common_full_tablet_wifionly.mk)
$(call inherit-product, $(LOCAL_PATH)/device.mk)
PRODUCT_NAME := lineage_zh960
PRODUCT_DEVICE := zh960
PRODUCT_BRAND := Jlinksz
PRODUCT_MODEL := ZH960
PRODUCT_MANUFACTURER := Jlinksz
endif
