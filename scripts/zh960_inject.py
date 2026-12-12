#!/usr/bin/env python3
# Синтетический ввод через uinput (модуль uinput в ядре) — автотесты UI без руки. Запуск НА планшете:
#   zh960_inject.py tap X Y            касание в координатах экрана (альбом 1280x800)
#   zh960_inject.py swipe X1 Y1 X2 Y2  свайп
#   zh960_inject.py key NAME           клавиша (power, volumeup, enter, ...)
# Касание идёт в систему панели (портрет 800x1280): u = Y, v = 1279 - X (поворот вывода 270°, как в DT тача).
import os, sys, time, struct, fcntl

UI_SET_EVBIT, UI_SET_KEYBIT, UI_SET_ABSBIT, UI_SET_PROPBIT = 0x40045564, 0x40045565, 0x40045567, 0x4004556e
UI_DEV_CREATE, UI_DEV_DESTROY = 0x5501, 0x5502
EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
BTN_TOUCH, KEY_POWER, KEY_VOLUMEUP, KEY_ENTER = 0x14a, 116, 115, 28
ABS_MT_SLOT, ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID = 0x2f, 0x35, 0x36, 0x39
INPUT_PROP_DIRECT = 1
KEYS = {"power": KEY_POWER, "volumeup": KEY_VOLUMEUP, "enter": KEY_ENTER}
W, H = 800, 1280

def ev(fd, t, c, v):
    os.write(fd, struct.pack("llHHi", 0, 0, t, c, v))

def mk(name, touch):
    fd = os.open("/dev/uinput", os.O_WRONLY | os.O_NONBLOCK)
    fcntl.ioctl(fd, UI_SET_EVBIT, EV_KEY); fcntl.ioctl(fd, UI_SET_EVBIT, EV_SYN)
    for k in (KEYS.values() if not touch else [BTN_TOUCH]):
        fcntl.ioctl(fd, UI_SET_KEYBIT, k)
    absinfo = [0] * 64 * 4
    if touch:
        fcntl.ioctl(fd, UI_SET_EVBIT, EV_ABS); fcntl.ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT)
        for a, mx in ((ABS_MT_SLOT, 1), (ABS_MT_POSITION_X, W - 1), (ABS_MT_POSITION_Y, H - 1), (ABS_MT_TRACKING_ID, 65535)):
            fcntl.ioctl(fd, UI_SET_ABSBIT, a); absinfo[a * 1 + 0] = 0
        # struct uinput_user_dev: name[80], id(4x u16), ff_effects_max, absmax[64], absmin[64], absfuzz[64], absflat[64]
        mx = [0] * 64; mx[ABS_MT_SLOT] = 1; mx[ABS_MT_POSITION_X] = W - 1; mx[ABS_MT_POSITION_Y] = H - 1; mx[ABS_MT_TRACKING_ID] = 65535
        body = struct.pack("80sHHHHi", name.encode(), 3, 0x1234, 0x5678, 1, 0) + struct.pack("64i", *mx) + b"\0" * (64 * 4 * 3)
    else:
        body = struct.pack("80sHHHHi", name.encode(), 3, 0x1234, 0x5679, 1, 0) + b"\0" * (64 * 4 * 4)
    os.write(fd, body); fcntl.ioctl(fd, UI_DEV_CREATE)
    time.sleep(1.5)   # дать системе подхватить устройство
    return fd

def touch(fd, x, y, down):
    u, v = int(y), int(1279 - x)
    if down:
        ev(fd, EV_ABS, ABS_MT_SLOT, 0); ev(fd, EV_ABS, ABS_MT_TRACKING_ID, 1)
        ev(fd, EV_ABS, ABS_MT_POSITION_X, u); ev(fd, EV_ABS, ABS_MT_POSITION_Y, v); ev(fd, EV_KEY, BTN_TOUCH, 1)
    else:
        ev(fd, EV_ABS, ABS_MT_SLOT, 0); ev(fd, EV_ABS, ABS_MT_TRACKING_ID, -1); ev(fd, EV_KEY, BTN_TOUCH, 0)
    ev(fd, EV_SYN, 0, 0)

def move(fd, x, y):
    ev(fd, EV_ABS, ABS_MT_POSITION_X, int(y)); ev(fd, EV_ABS, ABS_MT_POSITION_Y, int(1279 - x)); ev(fd, EV_SYN, 0, 0)

cmd = sys.argv[1]
if cmd == "tap":
    fd = mk("zh960-inject-touch", True); x, y = float(sys.argv[2]), float(sys.argv[3])
    touch(fd, x, y, True); time.sleep(0.12); touch(fd, x, y, False); time.sleep(0.3)
elif cmd == "swipe":
    fd = mk("zh960-inject-touch", True); x1, y1, x2, y2 = map(float, sys.argv[2:6])
    touch(fd, x1, y1, True)
    for i in range(1, 13):
        time.sleep(0.02); move(fd, x1 + (x2 - x1) * i / 12, y1 + (y2 - y1) * i / 12)
    touch(fd, x2, y2, False); time.sleep(0.3)
elif cmd == "key":
    fd = mk("zh960-inject-keys", False); k = KEYS[sys.argv[2]]
    ev(fd, EV_KEY, k, 1); ev(fd, EV_SYN, 0, 0); time.sleep(0.1); ev(fd, EV_KEY, k, 0); ev(fd, EV_SYN, 0, 0); time.sleep(0.3)
fcntl.ioctl(fd, UI_DEV_DESTROY)
