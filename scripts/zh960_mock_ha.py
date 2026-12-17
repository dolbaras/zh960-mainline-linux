#!/opt/ha/bin/python3
"""Мок Home Assistant для проверки zh960-panel без настоящего пароля (запускать на планшете: /opt/ha/bin/python3, aiohttp есть там).
OAuth-поток (логин test / пароль test), /auth/token, WebSocket: get_states, реестры, subscribe_events, call_service (toggle).
Датчик температуры меняется раз в 3 с. Порт 8124:  ZH960_HA_URL=http://localhost:8124 zh960-panel"""
import asyncio, json, random
from aiohttp import web, WSMsgType

ST = {}
def add(eid, state, **a):
    ST[eid] = {"entity_id": eid, "state": state, "attributes": a}

add("light.living", "on", friendly_name="Гостиная свет", brightness=180)
add("light.kitchen", "off", friendly_name="Кухня свет")
add("switch.heater", "off", friendly_name="Обогреватель")
add("input_boolean.guest", "on", friendly_name="Режим гостей")
add("cover.curtain", "closed", friendly_name="Шторы спальня")
add("scene.evening", "unknown", friendly_name="Вечер")
add("script.goodnight", "off", friendly_name="Спокойной ночи")
add("sensor.t_living", "22.46", friendly_name="Гостиная температура", unit_of_measurement="°C", device_class="temperature")
add("sensor.h_living", "48.2", friendly_name="Гостиная влажность", unit_of_measurement="%", device_class="humidity")
add("sensor.t_bed", "unavailable", friendly_name="Спальня температура", unit_of_measurement="°C")
add("binary_sensor.door", "off", friendly_name="Входная дверь", device_class="door")
add("sensor.tab_batt", "63", friendly_name="ZH960 батарея", unit_of_measurement="%", device_class="battery")
add("sensor.tab_temp", "41.5", friendly_name="ZH960 температура", unit_of_measurement="°C")
add("sun.sun", "above_horizon", friendly_name="Sun")

AREAS = [{"area_id": "living", "name": "Гостиная"}, {"area_id": "bed", "name": "Спальня"}, {"area_id": "kit", "name": "Кухня"}]
DEVS = [{"id": "d_tab", "manufacturer": "Jlinksz", "area_id": None}]
def ent(eid, area=None, dev=None, **k):
    return {"entity_id": eid, "area_id": area, "device_id": dev, "hidden_by": None, "disabled_by": None, "entity_category": None, **k}
ENTS = [ent("light.living", "living"), ent("light.kitchen", "kit"), ent("switch.heater", "bed"), ent("cover.curtain", "bed"),
        ent("sensor.t_living", "living"), ent("sensor.h_living", "living"), ent("sensor.t_bed", "bed"), ent("binary_sensor.door"),
        ent("scene.evening", "living"), ent("script.goodnight", "bed"),
        ent("sensor.tab_batt", None, "d_tab"), ent("sensor.tab_temp", None, "d_tab"),
        ent("sensor.hidden_diag", "living", entity_category="diagnostic")]
add("sensor.hidden_diag", "5", friendly_name="Диагностика")
clients = set()

async def push(eid):
    msg = {"type": "event", "event": {"event_type": "state_changed", "data": {"entity_id": eid, "new_state": ST[eid]}}}
    for ws, sub in list(clients):
        if sub:
            await ws.send_json({**msg, "id": sub})

async def ws_handler(req):
    ws = web.WebSocketResponse(heartbeat=30)
    await ws.prepare(req)
    await ws.send_json({"type": "auth_required", "ha_version": "mock"})
    m = await ws.receive_json()
    if m.get("access_token") != "A":
        await ws.send_json({"type": "auth_invalid", "message": "bad"})
        return ws
    await ws.send_json({"type": "auth_ok", "ha_version": "mock"})
    entry = [ws, None]
    clients.add(tuple(entry))
    sub = None
    async for raw in ws:
        if raw.type != WSMsgType.TEXT:
            continue
        m = json.loads(raw.data)
        i, t = m["id"], m["type"]
        res = None
        if t == "get_states": res = list(ST.values())
        elif t == "config/entity_registry/list": res = ENTS
        elif t == "config/device_registry/list": res = DEVS
        elif t == "config/area_registry/list": res = AREAS
        elif t == "subscribe_events":
            clients.discard((ws, None)); sub = i; clients.add((ws, sub)); res = None
        elif t == "call_service":
            for eid in m["target"]["entity_id"] if isinstance(m["target"]["entity_id"], list) else [m["target"]["entity_id"]]:
                s = ST[eid]
                if m["service"] == "toggle":
                    s["state"] = {"on": "off", "off": "on", "open": "closed", "closed": "open"}.get(s["state"], "on")
                    await push(eid)
                else:
                    print("service", m["domain"], m["service"], eid, flush=True)
        await ws.send_json({"id": i, "type": "result", "success": True, "result": res})
    clients.discard((ws, sub))
    return ws

async def flow_init(req):
    return web.json_response({"type": "form", "flow_id": "f1", "step_id": "init", "errors": {}})

async def flow_step(req):
    d = await req.json()
    if d.get("username") == "test" and d.get("password") == "test":
        return web.json_response({"type": "create_entry", "result": "CODE"})
    return web.json_response({"type": "form", "flow_id": "f1", "step_id": "init", "errors": {"base": "invalid_auth"}})

async def token(req):
    d = await req.post()
    if d.get("grant_type") == "authorization_code" and d.get("code") == "CODE":
        return web.json_response({"access_token": "A", "refresh_token": "R", "token_type": "Bearer", "expires_in": 1800})
    if d.get("grant_type") == "refresh_token" and d.get("refresh_token") == "R":
        return web.json_response({"access_token": "A", "token_type": "Bearer", "expires_in": 1800})
    return web.json_response({"error": "invalid_grant"}, status=400)

async def ticker(app):
    while True:
        await asyncio.sleep(3)
        v = round(22 + random.random(), 2)
        ST["sensor.t_living"]["state"] = str(v)
        await push("sensor.t_living")

async def start_bg(app):
    app["t"] = asyncio.create_task(ticker(app))

async def nf(r): return web.Response(status=404)
async def ok(r): return web.Response(status=200)
app = web.Application()
app.router.add_get("/api/onboarding", nf)
app.router.add_post("/auth/login_flow", flow_init)
app.router.add_post("/auth/login_flow/{id}", flow_step)
app.router.add_post("/auth/token", token)
app.router.add_post("/auth/revoke", ok)
app.router.add_get("/api/websocket", ws_handler)
app.on_startup.append(start_bg)
web.run_app(app, host="127.0.0.1", port=8124, print=None)
