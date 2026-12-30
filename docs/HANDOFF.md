# Передача работы (2026-12-20, вечер) — что делать дальше автономно

## Состояние
* Планшет оставлен в **Android LOS** (флаг `android_mode` одноразовый: `adb reboot`/перезагрузка вернёт в Nura). Отладочные флаги и журналы в /data/linux убраны (`android_debug`, `android_watch`).
* **Fox работает** (проверено 2026-12-20): USB-гаджет держится, adb/usb0, экран чистый; подробности — docs/RECOVERY.md «Fox: USB-сторож». Ramdisk в `/data/linux/fox/ramdisk.img` уже новый; пересбор rc/скрипта — `scripts/fox_repack.sh`.
* Камера в Android (Camera2) и в Linux (V4L2 `zh960-camera`) работает, docs/CAMERA.md. Нужна проверка на освещённой сцене и ориентации снимка пользователем.
* Android LOS: образы `~/build/zh960/a9/los/out/target/product/zh960/`. PE: готовые старые образы `~/build/zh960/pkg/pe-images/`, пересборка `scripts/a9_build.sh pe`.


## Порядок действий, когда Nura снова на связи
1. `scripts/sh6.sh 'uname -v'` — убедиться, что Nura отвечает.
2. `scripts/zh960_try_fox.sh` — зальёт новый Fox и перезагрузит со сторожем. Если `adb -s 0123456789ABCDEF` появился: `adb … shell dmesg`,
   `cat /hostdata/linux/fox_usb.log`, снимок экрана — fb0: `adb exec-out cat /dev/graphics/fb0` (RGB565 800×1280) → PNG.
   Проверить: USB держится дольше 1 минуты; adb push/pull; монтирование p2..p6; backup раздела; touch; перезагрузка Fox→Nura и Fox→Android.
   Если Fox не появился по adb: сторож вернёт планшет в Nura через 5–15 минут — тогда читать `/data/linux/early_kmsg.prev.txt` и `fox_usb.log`.
3. Android: `scripts/zh960_try_android.sh` (со сторожем), затем `adb -s 10.55.0.2:5555 …`. Пересборка vendor/system: `scripts/a9_build.sh los vendorimage systemimage`, заливка: `scripts/a9_deploy_parts.sh los vendor system ramdisk` (перезагружает в Nura сам).

## Нерешённое
* Тач: калибровка в ядре (`silead.calib`), значения по умолчанию run3 (`/data/linux/touch_calib` переопределяет); точность на краях не проверена пользователем.
* Звук в Android: вывод идёт (PCM RUNNING), громкость/микрофон не проверены. Bluetooth HAL падал в первом запуске (SIGSEGV до launcher) — перепроверить.
* Лаги интерфейса: zram, ondemand, hwui=opengl; замеров нет.
* Камера: в mainline нет ISP/M4U/SMI/сенсоров MT6582 (PLAN K.6–K.7) — не реализуема быстро; приложение камеры убрано debloat-ом.
* GPS: движок запускается и выходит (docs/STATUS, zh960-gps-fm-accdet).
* Fox: USB, выход в Android/Nura из меню (reboot recovery/bootloader — бить опасно: bootloader = тишина, только ручной сброс).
* docs: STATUS/PLAN/ANDROID9 обновить итогами; публикация `scripts/publish_public.sh` — только по просьбе пользователя.

## Ловушки
* `reboot bootloader` (в т.ч. при падении critical-службы init) = планшет молчит, спасает только ручное удержание питания.
* by-name в DT-fstab (docs/LAYOUT.md); `wlan_gen2` — только после launcher; lunch Fox без конвейера; не писать комментарий в конце строки `X := true`.
* adb только `-s`; чужие устройства не трогать; `adb root` не использовать; `su` в Android нет.
