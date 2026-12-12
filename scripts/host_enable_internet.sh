#!/bin/bash
# Даёт планшету интернет через ПК (NAT). Нужен root: запускать  sudo scripts/host_enable_internet.sh [выкл]
# Планшет: 10.55.0.2, шлюз 10.55.0.1 (этот адрес ПК получает по DHCP от планшета, MAC хоста фиксирован).
set -e
OUT=$(ip route show default | awk '/default/ {print $5; exit}')
if [ "$1" = "выкл" ]; then
  iptables -t nat -D POSTROUTING -s 10.55.0.0/24 -o "$OUT" -j MASQUERADE 2>/dev/null || true
  iptables -D FORWARD -i usb0 -o "$OUT" -j ACCEPT 2>/dev/null || true
  iptables -D FORWARD -i "$OUT" -o usb0 -m state --state RELATED,ESTABLISHED -j ACCEPT 2>/dev/null || true
  echo "NAT выключен"; exit 0
fi
sysctl -w net.ipv4.ip_forward=1 >/dev/null
iptables -t nat -A POSTROUTING -s 10.55.0.0/24 -o "$OUT" -j MASQUERADE
iptables -A FORWARD -i usb0 -o "$OUT" -j ACCEPT
iptables -A FORWARD -i "$OUT" -o usb0 -m state --state RELATED,ESTABLISHED -j ACCEPT
echo "NAT включён: usb0 -> $OUT"
