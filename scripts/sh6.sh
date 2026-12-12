#!/bin/bash
# выполняет команды на планшете по ssh: USB (IPv6 link-local на usb0 или 10.55.0.2), иначе — по Wi-Fi ($ZH960_WIFI_IP,
# по умолчанию 192.168.1.42: постоянный MAC из NVRAM → постоянный адрес от роутера)
SSHO=(-i ~/build/zh960/ssh/id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=8 -o LogLevel=ERROR)
WIFI=${ZH960_WIFI_IP:-192.168.1.42}
T=""
if ip link show usb0 >/dev/null 2>&1; then
  ip -6 addr show usb0 2>/dev/null | grep -q fe80 || { (nmcli dev connect usb0 >/dev/null 2>&1 &); for i in $(seq 1 40); do ip -6 addr show usb0 | grep -q fe80 && break; sleep 1; done; }
  ME=$(ip -6 addr show usb0 | grep -o 'fe80[0-9a-f:]*' | head -1)
  for i in 1 2 3 4 5; do
    T=$(ping -6 -c2 -W1 -I usb0 ff02::1 2>/dev/null | grep -o 'from fe80[0-9a-f:]*' | cut -d' ' -f2 | grep -v "^$ME$" | head -1); [ -n "$T" ] && break
  done
  [ -n "$T" ] && exec ssh -6 "${SSHO[@]}" root@$T%usb0 "$@"
  ping -c1 -W1 10.55.0.2 >/dev/null 2>&1 && exec ssh "${SSHO[@]}" root@10.55.0.2 "$@"   # Nura: IPv4 на USB
fi
ping -c2 -W2 "$WIFI" >/dev/null 2>&1 || { echo "планшет не найден ни на usb0, ни по Wi-Fi ($WIFI)" >&2; exit 9; }
exec ssh "${SSHO[@]}" root@"$WIFI" "$@"
