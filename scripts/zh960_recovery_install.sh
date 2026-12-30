#!/bin/bash
# Отправляет пакет (scripts/zh960_pack.sh) в recovery планшета по USB-сети.
# На планшете: меню recovery → «Install package (USB net)» (строка «жду пакет...», 10.55.0.2:2222).
#   scripts/zh960_recovery_install.sh файл.tar
set -eu
P=${1:?файл пакета}
H=${ZH960_RECOVERY_IP:-10.55.0.2}
[ -f "$P" ] || { echo "нет файла $P"; exit 1; }
ping -c1 -W2 $H >/dev/null 2>&1 || { echo "$H недоступен: планшет в recovery? кабель USB? (на ПК usb0 = 10.55.0.10/24)"; exit 1; }
SZ=$(stat -c %s "$P")
echo "отправка $P ($((SZ/1048576)) МБ) на $H:2222"
for i in $(seq 1 10); do
	if command -v pv >/dev/null; then pv -s "$SZ" "$P" | nc -q 5 $H 2222 && break
	else nc -q 5 $H 2222 < "$P" && break; fi
	echo "повтор подключения ($i)"; sleep 3
done
echo "передача завершена — ход установки смотрите на экране планшета"
