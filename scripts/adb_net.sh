#!/bin/bash
# Подключение к ZH960 в Android по сети: сначала USB-RNDIS (10.55.0.2:5555), если нет — Wi-Fi (192.168.1.42:5555, постоянный
# адрес из NVRAM-MAC). Печатает серийник транспорта для `adb -s`. Нужен, когда USB-кабель потерян/отключён.
# Пример: S=$(scripts/adb_net.sh) && adb -s $S shell uptime   (имя adb — только /usr/bin/adb; чужие устройства не трогаем)
# Известная причуда: сразу после connect транспорт бывает offline — скрипт повторяет, пока не станет device.
CANDS=("${ZH960_ADB_HOST:-10.55.0.2}:5555" "${ZH960_WIFI_IP:-192.168.1.42}:5555")
for round in 1 2 3 4 5 6; do
  for S in "${CANDS[@]}"; do
    ping -c1 -W1 "${S%%:*}" >/dev/null 2>&1 || continue
    /usr/bin/adb connect "$S" >/dev/null 2>&1
    sleep 2
    if [ "$(/usr/bin/adb -s "$S" get-state 2>/dev/null)" = device ]; then echo "$S"; exit 0; fi
    /usr/bin/adb disconnect "$S" >/dev/null 2>&1
  done
  sleep 3
done
echo "планшет не найден по adb ни по USB, ни по Wi-Fi" >&2
exit 1
