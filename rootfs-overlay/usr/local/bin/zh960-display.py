#!/opt/ha/bin/python3
"""Рисует экран статуса на встроенном дисплее через /dev/graphics/fb0 (800x1280, 32 бит, ландшафтная картинка повёрнута для панели)."""
import fcntl, mmap, os, struct, subprocess, time, socket
from PIL import Image, ImageDraw, ImageFont
W, H = 1280, 800
FONT = "/usr/share/fonts/dejavu/DejaVuSansMono.ttf"
BOLD = "/usr/share/fonts/dejavu/DejaVuSansMono-Bold.ttf"
BL = "/sys/class/leds/lcd-backlight/brightness"

def rd(p, d=""):
    try: return open(p).read().strip()
    except Exception: return d

def sh(c):
    try: return subprocess.run(c, shell=True, capture_output=True, text=True, timeout=5).stdout.strip()
    except Exception: return ""

def ips():
    out = {}
    for ifn in ("wlan0", "rndis0"):
        a = sh(f"ip -4 -o addr show {ifn} | awk '{{print $4}}'")
        out[ifn] = a or "—"
    return out

def draw():
    img = Image.new("RGB", (W, H), (12, 18, 30)); d = ImageDraw.Draw(img)
    f1, f2, f3 = ImageFont.truetype(BOLD, 64), ImageFont.truetype(FONT, 40), ImageFont.truetype(FONT, 30)
    d.text((50, 40), "ZH960  ·  Alpine + Home Assistant", font=f1, fill=(120, 200, 255))
    d.text((50, 130), time.strftime("%Y-%m-%d  %H:%M:%S"), font=f2, fill=(255, 255, 255))
    ip = ips()
    up = int(float(rd("/proc/uptime", "0").split()[0]))
    bat = rd("/sys/class/power_supply/battery/capacity", "?")
    st = rd("/sys/class/power_supply/battery/status", "?")
    ha = "работает" if sh("wget -q -O /dev/null -T 3 http://127.0.0.1:8123/ && echo ok") else "запускается…"
    rows = [
        ("Wi-Fi", ip["wlan0"]), ("USB-сеть", ip["rndis0"]),
        ("Home Assistant", f"{ha}   http://{ip['wlan0'].split('/')[0]}:8123"),
        ("MQTT", "порт 1883"), ("SSH", f"root@{ip['wlan0'].split('/')[0]}"),
        ("Батарея", f"{bat}%  ({st})"), ("Нагрузка", " ".join(rd("/proc/loadavg").split()[:3])),
        ("Аптайм", f"{up//3600} ч {up%3600//60} мин"), ("Ядро", sh("uname -r")),
    ]
    y = 230
    for k, v in rows:
        d.text((50, y), k + ":", font=f3, fill=(150, 170, 200)); d.text((380, y), v, font=f3, fill=(255, 255, 255)); y += 56
    return img.rotate(90, expand=True)   # fb портретный 800x1280, панель повёрнута (как fbcon=rotate:3)

def blit(img):
    fd = os.open("/dev/graphics/fb0", os.O_RDWR)
    var = bytearray(fcntl.ioctl(fd, 0x4600, bytes(160)))
    yoff = struct.unpack_from("<I", var, 20)[0]          # yoffset
    mm = mmap.mmap(fd, 800 * 3840 * 4, mmap.MAP_SHARED, mmap.PROT_WRITE | mmap.PROT_READ)
    raw = img.convert("RGBA").tobytes("raw", "BGRA")
    mm[yoff * 3200: yoff * 3200 + len(raw)] = raw
    struct.pack_into("<I", var, 20, yoff)
    try: fcntl.ioctl(fd, 0x4606, bytes(var))             # FBIOPAN_DISPLAY
    except OSError: pass
    mm.close(); os.close(fd)

if not rd(BL, "0") or rd(BL) == "0":
    try: open(BL, "w").write("128")
    except Exception: pass
while True:
    try: blit(draw())
    except Exception as e: print("display:", e, flush=True)
    time.sleep(10)
