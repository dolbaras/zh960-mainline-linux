#!/bin/sh
# Браузер киоска: ждёт HA на :8123 и открывает его на весь экран
export MOZ_ENABLE_WAYLAND=1 MOZ_WEBRENDER=0 LIBGL_ALWAYS_SOFTWARE=1
until wget -q -O /dev/null http://127.0.0.1:8123/ 2>/dev/null; do sleep 3; done
PROFILE=/root/kiosk-profile
mkdir -p "$PROFILE"
cat > "$PROFILE/user.js" <<'UJS'
user_pref("browser.shell.checkDefaultBrowser", false);
user_pref("browser.startup.homepage_override.mstone", "ignore");
user_pref("app.update.auto", false);
user_pref("app.update.enabled", false);
user_pref("gfx.webrender.software", true);
user_pref("layers.acceleration.disabled", true);
user_pref("media.hardware-video-decoding.enabled", false);
user_pref("toolkit.cosmeticAnimations.enabled", false);
user_pref("browser.sessionstore.resume_from_crash", false);
user_pref("dom.ipc.processCount", 1);
user_pref("browser.tabs.remote.autostart", true);
user_pref("browser.cache.memory.capacity", 32768);
user_pref("security.sandbox.warn_unsupported", false);
user_pref("widget.wayland.text-input.enabled", true);
user_pref("browser.aboutwelcome.enabled", false);
user_pref("datareporting.policy.dataSubmissionEnabled", false);
UJS
while :; do
    firefox-esr --kiosk --no-remote --profile "$PROFILE" http://127.0.0.1:8123/
    sleep 5
done
