#!/usr/bin/env python3
# Проба канала /dev/stpgps: шлёт первый пакет рукопожатия, который шлёт стоковый mnld (aa f0 6e 00 08 fe 1a …),
# и ждёт ответ чипа. На Android ответ приходит сразу (R 207 байт). Запускать на планшете.
import os, select, time, sys
H = bytes.fromhex('aaf06e0008fe1a0000000000c301a50200000000005800800480 7b0021000000'.replace(' ',''))
H += bytes(116 - len(H))
fd = os.open('/dev/stpgps', os.O_RDWR)
print('opened')
for i in range(int(sys.argv[1]) if len(sys.argv) > 1 else 5):
    n = os.write(fd, H); print('write', n, flush=True)
    r, _, _ = select.select([fd], [], [], 2)
    if r:
        d = os.read(fd, 4096); print('read', len(d), d[:32].hex(), flush=True)
    else:
        print('нет ответа за 2 с', flush=True)
os.close(fd)
