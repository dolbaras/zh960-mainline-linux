#!/usr/bin/env python3
# root: пишет сырые касания (evdev после DT-преобразований) и состояние подсветки в /tmp/zh960-calib-raw.txt
import struct, time, os, select
EV = '/dev/input/event2'
OUT = open('/tmp/zh960-calib-raw.txt', 'w', buffering=1)
fd = os.open(EV, os.O_RDONLY | os.O_NONBLOCK)
B = '/sys/class/backlight/lcd-backlight/'
def rd(p):
    try: return open(p).read().strip()
    except Exception: return '?'
x = y = None; down = False; lastb = None; tb = 0
while True:
    r, _, _ = select.select([fd], [], [], 0.2)
    now = time.time()
    if now - tb > 0.2:
        tb = now
        b = (rd(B + 'brightness'), rd(B + 'bl_power'))
        if b != lastb:
            OUT.write('%.3f BL %s %s\n' % (now, b[0], b[1])); lastb = b
    if not r: continue
    data = os.read(fd, 16 * 64)
    for i in range(0, len(data), 16):
        s, us, t, c, v = struct.unpack('llHHi', data[i:i + 16])
        if t == 3 and c in (0, 0x35): x = v
        elif t == 3 and c in (1, 0x36): y = v
        elif t == 1 and c == 0x14a:
            down = bool(v)
            OUT.write('%.3f %s %s %s\n' % (s + us / 1e6, 'DOWN' if v else 'UP', x, y))
        elif t == 0 and c == 0 and down:
            OUT.write('%.3f MOVE %s %s\n' % (s + us / 1e6, x, y))
