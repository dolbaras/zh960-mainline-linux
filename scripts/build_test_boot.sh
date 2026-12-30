#!/bin/bash
# Сборка тестового образа (mainline-ядро + DTB + мини-initramfs) в формате MTK LK.
# Результат: $B/test_boot.img  (НЕ прошивается автоматически)
set -euo pipefail
P="$(cd "$(dirname "$0")/.." && pwd)"
B=~/build/zh960; K=$B/linux; OUT=$B/out; mkdir -p "$OUT"
export ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf-

# 1) DTS платы -> дерево ядра (идемпотентно)
D=$K/arch/arm/boot/dts/mediatek
cp "$P/kernel/mt6582-jlinksz-zh960.dts" "$D/"
grep -q mt6582-jlinksz-zh960 "$D/Makefile" || \
  sed -i 's|^\tmt6582-prestigio-pmt5008-3g.dtb|\tmt6582-jlinksz-zh960.dtb \\\n&|' "$D/Makefile"

# 1a) наш USB-PHY MT6582 (kernel/files) -> дерево ядра (идемпотентно) + Kconfig/Makefile
cp "$P/kernel/files/phy-mt6582-usb.c" "$K/drivers/phy/mediatek/"
grep -q PHY_MT6582_USB "$K/drivers/phy/mediatek/Makefile" || echo 'obj-$(CONFIG_PHY_MT6582_USB)	+= phy-mt6582-usb.o' >> "$K/drivers/phy/mediatek/Makefile"
grep -q PHY_MT6582_USB "$K/drivers/phy/mediatek/Kconfig" || python3 -I - "$K/drivers/phy/mediatek/Kconfig" <<'PY'
import sys
p=sys.argv[1]; s=open(p).read()
add='config PHY_MT6582_USB\n\ttristate "MediaTek MT6582 USB2 PHY (device only)"\n\tdepends on OF && HAS_IOMEM\n\tselect GENERIC_PHY\n\thelp\n\t  Minimal USB2 PHY for MT6582.\n\n'
s=s.replace("config PHY_MTK_TPHY", add+"config PHY_MTK_TPHY",1); open(p,"w").write(s)
PY
"$K/scripts/config" --file "$K/.config" -e USB_MUSB_HDRC -e USB_MUSB_MEDIATEK -e PHY_MT6582_USB -e USB_ROLE_SWITCH -e USB_GADGET -e USB_ETH -e USB_ETH_EEM -d USB_MUSB_GADGET -d USB_MUSB_HOST -e USB_MUSB_DUAL_ROLE -d USB_MUSB_SUNXI -d USB_MUSB_TUSB6010 -d USB_MUSB_OMAP2PLUS -d USB_MUSB_DSPS -d USB_MUSB_UX500 -e INET -e NETDEVICES -e UNIX -e DEVTMPFS -e DEVTMPFS_MOUNT -e TTY -e UNIX98_PTYS -e PROC_FS -e SYSFS

# 1a2) платформа CONSYS/PMIC MT6582: pwrap+MT6323 без IRQ (патч 0005), затворы клоков, домен питания CONN
if ! grep -q mt6582-pwrap "$K/drivers/soc/mediatek/mtk-pmic-wrap.c"; then git -C "$K" apply "$P/kernel/patches/0005-mt6582-pwrap-mt6323-noirq-clk-conn-pd.patch"; fi
# arch timer: GPT6 открывает тактирование системного счётчика CA7 (как у MT6589/MT8127; без него CNTPCT=0) — патч 0008
if ! grep -q '"mediatek,mt6582") ||' "$K/arch/arm/mach-mediatek/mediatek.c"; then git -C "$K" apply "$P/kernel/patches/0008-arm-mediatek-mt6582-enable-arch-timer-counter.patch"; fi
# RTC MT6323: год от 1968, как у прошивок MTK (патч 0007; свойство mediatek,year-base-1968 в DT)
if ! grep -q year_base "$K/drivers/rtc/rtc-mt6397.c"; then git -C "$K" apply "$P/kernel/patches/0007-rtc-mt6397-year-base-1968.patch"; fi
cp "$P/kernel/files/clk-mt6582-gates.c" "$K/drivers/clk/mediatek/"
cp "$P/kernel/files/mt6582-conn-pd.c" "$K/drivers/pmdomain/mediatek/"
cp "$P/kernel/files/include/mediatek,mt6582-clk.h" "$K/include/dt-bindings/clock/"
# 1a3) тачскрин Silead GSL1680: polling-патч 0006, pinmux-мини-драйвер, I2C/input
if ! grep -q silead_ts_poll_work "$K/drivers/input/touchscreen/silead.c"; then git -C "$K" apply "$P/kernel/patches/0006-silead-polling-mode.patch"; fi
if ! grep -q silead_edge_fix "$K/drivers/input/touchscreen/silead.c"; then git -C "$K" apply "$P/kernel/patches/0009-silead-edge-stretch.patch"; fi
if ! grep -q "пустой слот SD" "$K/drivers/mmc/host/mtk-sd.c"; then git -C "$K" apply "$P/kernel/patches/0010-mtk-sd-quiet-empty-slot.patch"; fi
if grep -q "buffer_get(reader.read()?)" "$K/drivers/android/binder/thread.rs"; then git -C "$K" apply "$P/kernel/patches/0011-binder-rust-32bit-free-buffer.patch"; fi
if ! grep -q "приём (OUT) через DMA Inventra" "$K/drivers/usb/musb/musb_gadget.c"; then git -C "$K" apply "$P/kernel/patches/0012-musb-gadget-out-pio.patch"; fi
# 1a5) требования Android 9 к ядру (kernel/android.config; PLAN K.1) — для Nura безвредно
while IFS= read -r _l; do
  case "$_l" in CONFIG_*=n) "$K/scripts/config" --file "$K/.config" -d "${_l#CONFIG_}" ;; CONFIG_*=*) _k=${_l#CONFIG_}; "$K/scripts/config" --file "$K/.config" --set-val "${_k%%=*}" "${_k#*=}" ;; esac
done < "$P/kernel/android.config"
FWDIR="$HOME/build/zh960/fwdir"; mkdir -p "$FWDIR/silead"; cp "$P/touch-fw/builtin/silead/gsl1680-zh960.fw" "$FWDIR/silead/"  # путь без пробелов
# прошивка тача вшита в ядро (драйвер пробуется до монтирования rootfs); вариант подбирается копированием другого id*.fw
"$K/scripts/config" --file "$K/.config" --set-str EXTRA_FIRMWARE "silead/gsl1680-zh960.fw" --set-str EXTRA_FIRMWARE_DIR "$FWDIR"
cp "$P/kernel/files/mt6582-mfg-pd.c" "$K/drivers/pmdomain/mediatek/"
grep -q mt6582-mfg-pd "$K/drivers/pmdomain/mediatek/Makefile" || echo 'obj-$(CONFIG_MT6582_CONN_PM_DOMAIN) += mt6582-mfg-pd.o' >> "$K/drivers/pmdomain/mediatek/Makefile"
# 1a4) зарядка/батарея MT6323: драйвер + MFD-ячейка в списке без IRQ
cp "$P/kernel/files/mt6323-charger.c" "$K/drivers/soc/mediatek/"
grep -q mt6323-charger "$K/drivers/soc/mediatek/Makefile" || echo 'obj-$(CONFIG_POWER_SUPPLY) += mt6323-charger.o' >> "$K/drivers/soc/mediatek/Makefile"
grep -q '"mt6323-charger"' "$K/drivers/mfd/mt6397-core.c" || python3 -I - "$K/drivers/mfd/mt6397-core.c" <<'PY'
import sys
p=sys.argv[1]; s=open(p).read()
a=s.index("mt6323_noirq_devs[] = {"); b=s.index("\n};", a)
s=s[:b]+'\n\t{\n\t\t.name = "mt6323-charger",\n\t\t.of_compatible = "jlinksz,mt6323-charger",\n\t},'+s[b:]
open(p,"w").write(s)
PY
cp "$P/kernel/files/mt6582-bls-backlight.c" "$K/drivers/soc/mediatek/"
grep -q mt6582-bls-backlight "$K/drivers/soc/mediatek/Makefile" || echo 'obj-$(CONFIG_BACKLIGHT_CLASS_DEVICE) += mt6582-bls-backlight.o' >> "$K/drivers/soc/mediatek/Makefile"
# 1a6) звук: ALSA-драйвер AFE MT6582 + аналоговая часть MT6323 (sound/drivers)
cp "$P/kernel/files/mt6582-afe.c" "$K/sound/drivers/"
grep -q SND_MT6582_AFE "$K/sound/drivers/Makefile" || echo 'obj-$(CONFIG_SND_MT6582_AFE) += mt6582-afe.o' >> "$K/sound/drivers/Makefile"
grep -q SND_MT6582_AFE "$K/sound/drivers/Kconfig" || python3 -I - "$K/sound/drivers/Kconfig" <<'PY'
import sys
p=sys.argv[1]; s=open(p).read()
add='config SND_MT6582_AFE\n\ttristate "MT6582 AFE + MT6323 audio (ZH960)"\n\tdepends on SND && OF && HAS_IOMEM\n\tselect SND_PCM\n\thelp\n\t  Playback through the MT6582 AFE (DL1) and MT6323 headphone DAC.\n\n'
i=s.rindex("endif\t# SND_DRIVERS"); s=s[:i]+add+s[i:]; open(p,"w").write(s)
PY
# 1a5) KMS-вывод MT6582 (слой 2 OVL, CMA-буферы, vblank по таймеру) вместо simpledrm
cp "$P/kernel/files/mt6582-ovl-drm.c" "$K/drivers/gpu/drm/tiny/"
grep -q mt6582-ovl-drm "$K/drivers/gpu/drm/tiny/Makefile" || echo 'obj-$(CONFIG_DRM_MT6582_OVL) += mt6582-ovl-drm.o' >> "$K/drivers/gpu/drm/tiny/Makefile"
grep -q DRM_MT6582_OVL "$K/drivers/gpu/drm/tiny/Kconfig" || cat >> "$K/drivers/gpu/drm/tiny/Kconfig" <<'KEOF'

config DRM_MT6582_OVL
	tristate "MT6582 OVL scanout (ZH960)"
	depends on DRM && OF
	select DRM_CLIENT_SELECTION
	select DRM_GEM_DMA_HELPER
	select DRM_KMS_HELPER
	help
	  Minimal KMS driver scanning out through the MT6582 DISP OVL layer 2.
KEOF
# снимок экрана для отладки: debugfs dri/N/scanout (только чтение, только root); без него интерфейс не посмотреть удалённо
grep -q DRM_MT6582_OVL_DEBUG "$K/drivers/gpu/drm/tiny/Kconfig" || cat >> "$K/drivers/gpu/drm/tiny/Kconfig" <<'KEOF'

config DRM_MT6582_OVL_DEBUG
	bool "MT6582 OVL: debugfs scanout dump (ZH960)"
	depends on DRM_MT6582_OVL && DEBUG_FS
	help
	  Exposes the raw scanned-out buffer in debugfs (dri/N/scanout) for remote screenshots.
KEOF
"$K/scripts/config" --file "$K/.config" -e DRM_MT6582_OVL_DEBUG
"$K/scripts/config" --file "$K/.config" -e DRM_MT6582_OVL -e ZRAM -e ZRAM_BACKEND_LZO -e ZRAM_BACKEND_ZSTD -e ZRAM_BACKEND_LZ4 -e CRYPTO_LZ4
"$K/scripts/config" --file "$K/.config" -e INPUT_KEYBOARD -e KEYBOARD_MT6779 -e USER_NS -e SYN_COOKIES -m SND_MT6582_AFE -m FUSE_FS -m EXFAT_FS -m INPUT_UINPUT  # INPUT_UINPUT: синтетический ввод (автотесты UI без руки); FUSE_FS: xdg-document-portal (WebKit/GTK в киоске) монтирует /run/user/UID/doc; USER_NS: bubblewrap (песочница WebKit/Epiphany, xdg-dbus-proxy)
"$K/scripts/config" --file "$K/.config" -m WWAN  # порт AT модема /dev/wwan0at0 (модуль, modem/; в образ не входит)

# диагностика зависаний (2026-12-07): стек на экран до сброса WDT
"$K/scripts/config" --file "$K/.config" -e DEBUG_KERNEL -e SOFTLOCKUP_DETECTOR -e DETECT_HUNG_TASK --set-val DEFAULT_HUNG_TASK_TIMEOUT 10 -e WQ_WATCHDOG -e BOOTPARAM_SOFTLOCKUP_PANIC_NOT_SET 2>/dev/null || "$K/scripts/config" --file "$K/.config" -e DEBUG_KERNEL -e SOFTLOCKUP_DETECTOR -e DETECT_HUNG_TASK --set-val DEFAULT_HUNG_TASK_TIMEOUT 10 -e WQ_WATCHDOG
# самовосстановление (2026-12-09): детектор жёстких блокировок buddy (соседний CPU следит), паника -> перезагрузка, pstore
"$K/scripts/config" --file "$K/.config" -e HARDLOCKUP_DETECTOR -e HARDLOCKUP_DETECTOR_PREFER_BUDDY -e HARDLOCKUP_DETECTOR_BUDDY --set-val PANIC_TIMEOUT 10 -e PSTORE_RAM
cp "$P/kernel/files/zh960-board.c" "$K/drivers/soc/mediatek/"
# OTG (хост/устройство, VBUS по GPIO12, ID по GPIO17) + USB-последовательные адаптеры (Zigbee-стики) модулями
cp "$P/kernel/files/zh960-otg.c" "$K/drivers/soc/mediatek/"
grep -q zh960-otg "$K/drivers/soc/mediatek/Makefile" || echo 'obj-$(CONFIG_USB_ROLE_SWITCH) += zh960-otg.o' >> "$K/drivers/soc/mediatek/Makefile"
"$K/scripts/config" --file "$K/.config" -e USB_SERIAL -m USB_ACM -m USB_SERIAL_CP210X -m USB_SERIAL_CH341 -m USB_SERIAL_FTDI_SIO -m USB_SERIAL_PL2303 -e USB_SERIAL_GENERIC -e USB_HIDDEV -e USB_STORAGE
# частота CPU 598–1040 МГц (ARMPLL, без смены напряжения) — модулем, грузится из /etc/modules-load.d/zh960.conf (пакет устройства)
cp "$P/kernel/files/zh960-cpufreq.c" "$K/drivers/cpufreq/"
grep -q zh960-cpufreq "$K/drivers/cpufreq/Makefile" || echo 'obj-m += zh960-cpufreq.o' >> "$K/drivers/cpufreq/Makefile"
cp "$P/kernel/files/zh960-sleep.c" "$K/drivers/soc/mediatek/"	# пробуждение из сна и будильник RTC (только модуль)
grep -q zh960-sleep "$K/drivers/soc/mediatek/Makefile" || echo 'obj-m += zh960-sleep.o' >> "$K/drivers/soc/mediatek/Makefile"
grep -q zh960-board "$K/drivers/soc/mediatek/Makefile" || echo 'obj-y += zh960-board.o' >> "$K/drivers/soc/mediatek/Makefile"
"$K/scripts/config" --file "$K/.config" -e COMMON_CLK_MT6582_GATES -e MT6582_CONN_PM_DOMAIN -e MTK_PMIC_WRAP -e MFD_MT6397 -e REGULATOR_MT6323 -e RTC_CLASS -e RTC_DRV_MT6397 -e REGULATOR_FIXED_VOLTAGE -e POWER_RESET -e POWER_RESET_MT6323 -e POWER_SUPPLY -e DRM_SIMPLEDRM -d FB_SIMPLE -m DRM_LIMA -e DRM_SCHED -e DRM_SHMEM_HELPER -e I2C -e I2C_MT65XX -e INPUT_TOUCHSCREEN -e TOUCHSCREEN_SILEAD -e INPUT_EVDEV -e GPIO_GENERIC_PLATFORM -e FW_LOADER -e BACKLIGHT_CLASS_DEVICE -e IIO -e DA311 -e DA280 -e KXCJK1013 -e IIO_ST_ACCEL_3AXIS \
  -m BT -m BT_HCIVHCI -m BT_HIDP -m BT_RFCOMM -e BT_BREDR -e BT_LE -m UHID -e HID -m CFG80211 -e NET -e WIRELESS \
  -e NETFILTER -e NF_CONNTRACK -e NF_NAT -e NF_TABLES -e NF_TABLES_IPV4 -e NFT_NAT -e NFT_MASQ -e IP_NF_IPTABLES -e IP_NF_NAT -e IP_NF_TARGET_MASQUERADE -e IP_NF_FILTER -e NF_TABLES_INET -e NF_TABLES_IPV6 -e NF_TABLES_NETDEV -e NFT_CT -e NFT_LOG -e NFT_LIMIT -e NFT_REJECT -e NFT_REJECT_INET -e NFT_COUNTER -e NFT_FIB -e NFT_FIB_INET -e NFT_FIB_IPV4 -e NFT_FIB_IPV6 -e NF_REJECT_IPV4 -e NF_REJECT_IPV6 -e NF_DEFRAG_IPV4 -e NF_DEFRAG_IPV6 -e NETFILTER_XT_MATCH_CONNTRACK -e NETFILTER_XT_MATCH_STATE

# 1b) вшитый initramfs (не зависим от ramdisk, который кладёт LK) + watchdog не кормится ядром
# по умолчанию — рабочий режим (монтирование /data и switch_root в Nura); отладочный init: INIT_CFLAGS=" " (пробел)
arm-linux-gnueabihf-gcc -static -Os ${INIT_CFLAGS:--DROOTFS_BOOT -DNO_REPORT} -o "$OUT/init" "$P/initramfs/init.c"
cp "$P/initramfs/net.sh" "$OUT/net.sh"; cp "$P/initramfs/boot.sh" "$OUT/boot.sh"
# recovery (меню на fb0/тач/кнопки, initramfs/recovery.c) и его действия
arm-linux-gnueabihf-gcc -static -Os -s -Wl,--gc-sections -Wno-format-truncation -o "$OUT/recovery" "$P/initramfs/recovery.c" -I"$P/initramfs"
cp "$P/initramfs/recovery.sh" "$OUT/recovery.sh"
sed -e "s|@RECOVERY@|$OUT/recovery|" -e "s|@RECOVERYSH@|$OUT/recovery.sh|" -e "s|@INIT@|$OUT/init|" -e "s|@BUSYBOX@|$B/dl/busybox-armv7l|" -e "s|@NETSH@|$OUT/net.sh|" -e "s|@BOOTSH@|$OUT/boot.sh|" "$P/initramfs/initramfs.list" > "$OUT/initramfs.list"
"$K/scripts/config" --file "$K/.config" --set-str INITRAMFS_SOURCE "$OUT/initramfs.list" --disable WATCHDOG_HANDLE_BOOT_ENABLED
make -C "$K" olddefconfig >/dev/null

# 2) ядро + dtb
nice make -C "$K" -j10 zImage mediatek/mt6582-jlinksz-zh960.dtb >"$OUT/kbuild.log" 2>&1 || { tail -20 "$OUT/kbuild.log"; exit 1; }
cat "$K/arch/arm/boot/zImage" "$D/mt6582-jlinksz-zh960.dtb" > "$OUT/zImage-dtb"

# 3) ramdisk-заглушка (пустой cpio): LK требует ramdisk, а реальный initramfs уже внутри ядра
printf '' | cpio -o -H newc --quiet | gzip -9 > "$OUT/ramdisk.cpio.gz"

# 4) MTK-заголовки + boot.img с теми же параметрами, что у стоковых образов
python3 -I "$P/scripts/mtk_wrap.py" "$OUT/zImage-dtb"       "$OUT/kernel.mtk"  KERNEL
python3 -I "$P/scripts/mtk_wrap.py" "$OUT/ramdisk.cpio.gz"  "$OUT/ramdisk.mtk" "${RD_NAME:-RECOVERY}"   # слот recovery: LK требует имя RECOVERY (для слота boot — ROOTFS)
python3 -I "$P/scripts/pack_bootimg.py" "$OUT/kernel.mtk" "$OUT/ramdisk.mtk" "$OUT/test_boot.img" 0x10008000 0x14000000 0x10f00000 0x10000100
SZ=$(stat -c %s "$OUT/test_boot.img"); echo "test_boot.img: $SZ bytes (лимит раздела recovery 16777216, bootimg 15728640)"
[ "$SZ" -le 15728640 ] || { echo "СЛИШКОМ БОЛЬШОЙ"; exit 1; }
