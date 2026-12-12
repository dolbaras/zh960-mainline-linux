#!/opt/ha/bin/python3
"""Публикует состояние планшета (батарея, температура, нагрузка, память, Wi-Fi) в локальный MQTT с HA discovery
и принимает команду яркости подсветки (/sys/class/leds/lcd-backlight/brightness)."""
import glob, json, os, time, subprocess
import paho.mqtt.client as mqtt

BASE = "zh960"
DEV = {"identifiers": ["zh960_tablet"], "name": "ZH960", "manufacturer": "Jlinksz", "model": "ZH960 (MT6582)"}
BL = next((p for p in ("/sys/class/backlight/lcd-backlight/brightness", "/sys/class/leds/lcd-backlight/brightness") if os.path.exists(p)), "/sys/class/leds/lcd-backlight/brightness")

def rd(p, d=""):
    try: return open(p).read().strip()
    except Exception: return d

def batt():
    u = {}
    for l in rd("/sys/class/power_supply/battery/uevent").splitlines():
        if "=" in l: k, v = l.split("=", 1); u[k.replace("POWER_SUPPLY_", "")] = v
    return u

CCC = "/sys/class/power_supply/battery/constant_charge_current_max"
_chr_since = None

def charge_policy():
    """Ток заряда как в стоке (cust_charging.h): USB-порт ПК 450 мА (500 в стоке, ближайший код CS_VTH ниже),
    сетевой адаптер 650 мА. BC1.1 в драйвере нет (детект трогает USB-PHY и рвёт USB-сеть), поэтому признак адаптера:
    питание есть > 10 с, а USB-хост так и не сконфигурировал гаджет. Спящий ПК (suspended) — тоже 450."""
    global _chr_since
    online = rd("/sys/class/power_supply/charger/online") == "1"
    if not online:
        _chr_since = None
        return
    if _chr_since is None:
        _chr_since = time.monotonic()
    udc = " ".join(rd(p) for p in glob.glob("/sys/class/udc/*/state"))
    host = any(w in udc for w in ("configured", "suspended", "addressed"))
    if not host and time.monotonic() - _chr_since < 10:
        return
    want = "450000" if host else "650000"
    if rd(CCC) not in ("", want):
        try:
            open(CCC, "w").write(want)
        except OSError:
            pass

def state():
    b = batt(); s = {}
    s["battery"] = int(b.get("CAPACITY", 0))
    # stock-ядро: BATT_VOL (мВ), BATT_TEMP (0,1 °C); mainline (mt6323-charger): VOLTAGE_NOW (мкВ), температуры нет
    s["battery_voltage"] = int(b["BATT_VOL"]) / 1000 if "BATT_VOL" in b else int(b.get("VOLTAGE_NOW", 0)) / 1e6
    s["battery_temp"] = int(b["BATT_TEMP"]) / 10 if "BATT_TEMP" in b else (int(b["TEMP"]) / 10 if "TEMP" in b else None)
    s["charge_current_max"] = int(rd(CCC, "0") or 0) // 1000 or None
    s["battery_current"] = int(b.get("CURRENT_NOW", 0)) / 1000 if "CURRENT_NOW" in b else None
    s["charging"] = b.get("STATUS", "?")
    s["power_source"] = "AC" if rd("/sys/class/power_supply/ac/online") == "1" else ("USB" if "1" in (rd("/sys/class/power_supply/usb/online"), rd("/sys/class/power_supply/charger/online")) else "battery")
    t = rd("/sys/class/thermal/thermal_zone0/temp")
    s["cpu_temp"] = int(t) / 1000 if t.lstrip("-").isdigit() else None
    s["load"] = float(rd("/proc/loadavg").split()[0] or 0)
    mi = {l.split(":")[0]: int(l.split()[1]) for l in rd("/proc/meminfo").splitlines() if ":" in l}
    s["mem_used"] = round(100 * (1 - (mi.get("MemFree", 0) + mi.get("Cached", 0) + mi.get("Buffers", 0)) / max(mi.get("MemTotal", 1), 1)), 1)
    s["uptime"] = int(float(rd("/proc/uptime").split()[0] or 0))
    try:
        out = subprocess.run(["iw", "dev", "wlan0", "link"], capture_output=True, text=True, timeout=5).stdout
        s["wifi_signal"] = next((int(l.split()[1]) for l in out.splitlines() if "signal:" in l), None)
    except Exception: s["wifi_signal"] = None
    s["backlight"] = int(rd(BL, "0") or 0)
    return s

SENS = [  # key, name, unit, device_class, state_class
    ("battery", "Батарея", "%", "battery", "measurement"),
    ("battery_voltage", "Напряжение батареи", "V", "voltage", "measurement"),
    ("battery_current", "Ток батареи", "mA", "current", "measurement"),
    ("battery_temp", "Температура батареи", "°C", "temperature", "measurement"),
    ("cpu_temp", "Температура CPU", "°C", "temperature", "measurement"),
    ("load", "Нагрузка (1 мин)", None, None, "measurement"),
    ("mem_used", "Память занята", "%", None, "measurement"),
    ("uptime", "Аптайм", "s", "duration", "total_increasing"),
    ("wifi_signal", "Сигнал Wi-Fi", "dBm", "signal_strength", "measurement"),
    ("charging", "Состояние зарядки", None, None, None),
    ("power_source", "Источник питания", None, None, None),
]

def on_connect(c, ud, flags, rc, props=None):
    for k, name, unit, dc, sc in SENS:
        cfg = {"name": name, "unique_id": "zh960_" + k, "state_topic": f"{BASE}/state", "value_template": "{{ value_json.%s }}" % k, "device": DEV}
        if unit: cfg["unit_of_measurement"] = unit
        if dc: cfg["device_class"] = dc
        if sc: cfg["state_class"] = sc
        c.publish(f"homeassistant/sensor/zh960_{k}/config", json.dumps(cfg, ensure_ascii=False), retain=True)
    num = {"name": "Яркость экрана", "unique_id": "zh960_backlight", "command_topic": f"{BASE}/backlight/set", "state_topic": f"{BASE}/state",
           "value_template": "{{ value_json.backlight }}", "min": 0, "max": 255, "step": 5, "mode": "slider", "device": DEV}
    c.publish("homeassistant/number/zh960_backlight/config", json.dumps(num, ensure_ascii=False), retain=True)
    c.subscribe(f"{BASE}/backlight/set")

def on_message(c, ud, msg):
    try:
        v = max(0, min(255, int(float(msg.payload.decode()))))
        open(BL, "w").write(str(v))
    except Exception as e:
        print("backlight:", e, flush=True)

c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2) if hasattr(mqtt, "CallbackAPIVersion") else mqtt.Client()
c.on_connect, c.on_message = on_connect, on_message
while True:
    try:
        c.connect("127.0.0.1", 1883, 30); break
    except Exception: time.sleep(3)
c.loop_start()
n = 0
while True:
    charge_policy()
    if n % 3 == 0:
        c.publish(f"{BASE}/state", json.dumps(state()))
    n += 1
    time.sleep(10)
