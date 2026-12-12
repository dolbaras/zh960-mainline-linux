#!/opt/ha/bin/python3
"""BLE-сканер поверх сырого HCI (/dev/stpbt, MediaTek). В ядре 3.4 нет Bluetooth-стека, поэтому HCI разбираем сами.
Публикует: zh960/ble/<MAC> (JSON: rssi, имя, производитель, service data) и для термометров ATC1441/pvvx (UUID 0x181A)
создаёт сенсоры HA через MQTT discovery."""
import json, os, select, struct, time
import paho.mqtt.client as mqtt

def hci(fd, opcode, params=b"", wait=2.0):
    os.write(fd, struct.pack("<BHB", 1, opcode, len(params)) + params)
    t = time.time()
    while time.time() - t < wait:
        r, _, _ = select.select([fd], [], [], 0.5)
        if r:
            d = os.read(fd, 300)
            if d[:2] == b"\x04\x0e" and d[4:6] == struct.pack("<H", opcode): return d[6:]
    return None

def parse_ad(data):
    out = {}; i = 0
    while i < len(data):
        n = data[i]
        if n == 0: break
        t = data[i + 1] if i + 1 < len(data) else 0; v = data[i + 2:i + 1 + n]
        if t in (8, 9): out["name"] = v.decode("utf-8", "replace")
        elif t == 0xFF and len(v) >= 2: out["manufacturer"] = v.hex()
        elif t == 0x16 and len(v) >= 2: out.setdefault("service", {})[f"{v[1]:02x}{v[0]:02x}"] = v[2:].hex()
        i += n + 1
    return out

def decode_thermo(mac, sd):
    b = bytes.fromhex(sd)
    if len(b) >= 13 and b[:6][::-1].hex() == mac.replace(":", "").lower():           # pvvx custom
        t, h, mv, pct = struct.unpack_from("<hHHB", b, 6)
        return {"temperature": t / 100, "humidity": h / 100, "battery": pct, "voltage": mv / 1000}
    if len(b) >= 13 and b[:6].hex() == mac.replace(":", "").lower():                 # ATC1441
        t, h, pct, mv = struct.unpack_from(">hBBH", b, 6)
        return {"temperature": t / 10, "humidity": h, "battery": pct, "voltage": mv / 1000}
    return None

c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2) if hasattr(mqtt, "CallbackAPIVersion") else mqtt.Client()
while True:
    try: c.connect("127.0.0.1", 1883, 30); break
    except Exception: time.sleep(3)
c.loop_start()

fd = os.open("/dev/stpbt", os.O_RDWR)
hci(fd, 0x0C03)                                              # Reset
hci(fd, 0x0C01, bytes([0xff] * 7 + [0x3f]))                  # Set Event Mask (с LE meta)
hci(fd, 0x2001, bytes([0x1f, 0, 0, 0, 0, 0, 0, 0]))          # LE Set Event Mask
hci(fd, 0x200B, struct.pack("<BHHBB", 1, 0x0060, 0x0030, 0, 0))   # LE Set Scan Params: active, 60ms/30ms
hci(fd, 0x200C, bytes([1, 0]))                               # LE Scan Enable, без фильтра дублей
print("BLE scan started", flush=True)
last, known = {}, set()
while True:
    r, _, _ = select.select([fd], [], [], 5)
    if not r: continue
    d = os.read(fd, 400)
    if d[:2] != b"\x04\x3e" or len(d) < 6 or d[3] != 0x02: continue
    n = d[4]; p = 5
    for _ in range(n):
        try:
            et, at = d[p], d[p + 1]; mac = ":".join("%02X" % x for x in d[p + 2:p + 8][::-1]); ln = d[p + 8]
            ad = d[p + 9:p + 9 + ln]; rssi = struct.unpack("b", d[p + 9 + ln:p + 10 + ln])[0]; p += 10 + ln
        except Exception: break
        now = time.time()
        if now - last.get(mac, 0) < 10: continue
        last[mac] = now
        info = parse_ad(ad); info.update({"mac": mac, "rssi": rssi, "ts": int(now)})
        c.publish(f"zh960/ble/{mac.replace(':', '')}", json.dumps(info, ensure_ascii=False))
        sd = info.get("service", {}).get("181a")
        if sd:
            th = decode_thermo(mac, sd)
            if th:
                key = mac.replace(":", "").lower()
                if key not in known:
                    known.add(key)
                    dev = {"identifiers": ["ble_" + key], "name": "BLE термометр " + mac[-5:], "model": "ATC/pvvx"}
                    for k, unit, dc in (("temperature", "°C", "temperature"), ("humidity", "%", "humidity"), ("battery", "%", "battery"), ("voltage", "V", "voltage")):
                        cfg = {"name": k, "unique_id": f"ble_{key}_{k}", "state_topic": f"zh960/ble_th/{key}", "value_template": "{{ value_json.%s }}" % k,
                               "unit_of_measurement": unit, "device_class": dc, "state_class": "measurement", "device": dev}
                        c.publish(f"homeassistant/sensor/ble_{key}_{k}/config", json.dumps(cfg), retain=True)
                c.publish(f"zh960/ble_th/{key}", json.dumps(th))
