#!/usr/bin/env python3
# Скриншот планшета без PIL: zh960_screenshot.py out.png  (читает /sys/kernel/debug/dri/0/scanout по ssh через scripts/sh6.sh;
# нужен CONFIG_DRM_MT6582_OVL_DEBUG). Буфер XRGB8888 800x1280 (портрет) поворачивается в альбом (вывод rotate=270).
import subprocess, sys, zlib, struct, os
P = os.path.dirname(os.path.abspath(__file__))
raw = subprocess.check_output([os.path.join(P, "sh6.sh"), "cat /sys/kernel/debug/dri/0/scanout"])[-800 * 1280 * 4:]
W, H = 800, 1280
rows = []
for y in range(W):
    row = bytearray(b'\x00')
    for x in range(H):
        i = ((H - 1 - x) * W + y) * 4
        row += bytes((raw[i + 2], raw[i + 1], raw[i]))
    rows.append(bytes(row))
def chunk(t, d):
    c = struct.pack('>I', len(d)) + t + d
    return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
open(sys.argv[1], 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', H, W, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(b''.join(rows), 6)) + chunk(b'IEND', b''))
