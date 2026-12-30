# OrangeFox/TWRP для ZH960 (MediaTek MT6582, 1 ГБ ОЗУ) на нашем ядре Linux 7.4
$(call inherit-product, $(SRC_TARGET_DIR)/product/base.mk)

# Inherit from twrp product configuration
$(call inherit-product, vendor/twrp/config/common.mk)

# Inherit from this device
$(call inherit-product, device/jlinksz/zh960/device.mk)

PRODUCT_RELEASE_NAME := zh960
PRODUCT_DEVICE := zh960
PRODUCT_NAME := twrp_zh960
PRODUCT_BRAND := Jlinksz
PRODUCT_MODEL := ZH960
PRODUCT_MANUFACTURER := Jlinksz
