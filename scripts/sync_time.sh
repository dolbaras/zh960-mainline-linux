#!/bin/bash
# Выставляет на планшете (ssh root@10.55.0.2) время с ПК и обновляет штамп на случай перезагрузки без ПК.
K=~/build/zh960/ssh/id_ed25519
ssh -i $K -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR root@10.55.0.2 "date -s @$(date +%s) >/dev/null; echo $(date +%s) > /etc/zh960-time-stamp; date"
