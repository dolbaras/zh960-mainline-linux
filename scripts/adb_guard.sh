# Все adb-команды идут только на ZH960 (ADB_SERIAL), чужие устройства не затрагиваются.
# Подключается через `source "$(dirname "$0")/adb_guard.sh"` в начале скрипта. Любой adb (в т.ч. `timeout 10 adb ...`,
# где функция не действует) идёт только на ADB_SERIAL: ANDROID_SERIAL экспортируется внутри скрипта.
: "${ADB_SERIAL:=0123456789ABCDEF}"
export ANDROID_SERIAL=$ADB_SERIAL
adb() {
  if [ "${1:-}" = devices ]; then command adb "$@" | awk -v s="$ADB_SERIAL" 'NR==1||$1==s'   # чужие устройства не показываем
  else command adb -s "$ADB_SERIAL" "$@"; fi
}
