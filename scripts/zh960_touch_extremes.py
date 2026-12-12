#!/usr/bin/env python3
# Пассивный регистратор тача (читает /dev/input/eventN silead_ts без захвата): крайние значения осей и первая точка каждого касания.
# Запуск на планшете: zh960_touch_extremes.py [секунд] -> /root/touch-extremes.txt (сводка) и /root/touch-starts.txt (первые точки).
import os, sys, struct, time, select
dev = None
for n in sorted(os.listdir("/sys/class/input")):
    if n.startswith("event") and open("/sys/class/input/%s/device/name" % n).read().strip() == "silead_ts":
        dev = "/dev/input/" + n
fd = os.open(dev, os.O_RDONLY | os.O_NONBLOCK)
T = float(sys.argv[1]) if len(sys.argv) > 1 else 1800
end = time.time() + T
sz = struct.calcsize("llHHi")
x = y = None; lo = {"x": 99999, "y": 99999}; hi = {"x": -1, "y": -1}; first = True; n = 0
starts = open("/root/touch-starts.txt", "a")
def dump():
    open("/root/touch-extremes.txt", "w").write("touches=%d rawX %s..%s rawY %s..%s (оси как после DT: X=ось панели u, Y=ось v)\n" % (n, lo["x"], hi["x"], lo["y"], hi["y"]))
while time.time() < end:
    if not select.select([fd], [], [], 1)[0]:
        continue
    try:
        data = os.read(fd, sz * 64)
    except BlockingIOError:
        continue
    for i in range(0, len(data) - sz + 1, sz):
        _, _, t, c, v = struct.unpack("llHHi", data[i:i + sz])
        if t == 3 and c in (0x35, 0):
            x = v
        elif t == 3 and c in (0x36, 1):
            y = v
        elif t == 3 and c == 0x39:
            first = v != -1 and first or v != -1
            if v != -1:
                first = True; n += 1
        elif t == 0 and x is not None and y is not None:
            lo["x"] = min(lo["x"], x); hi["x"] = max(hi["x"], x); lo["y"] = min(lo["y"], y); hi["y"] = max(hi["y"], y)
            if first:
                starts.write("%.2f %d %d\n" % (time.time(), x, y)); starts.flush(); first = False
            dump()
