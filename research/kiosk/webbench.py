#!/usr/bin/env python3
# Замер загрузки страницы в WebKitGTK: GTK3 (WebKit2 4.1) против GTK4 (WebKit 6.0, тот же движок, что у Epiphany).
# usage: webbench.py gtk3|gtk4 URL [accel: never|always|ondemand]
# Печатает время до COMMITTED и FINISHED (load-changed) и до первого кадра (кадры окна) — в миллисекундах.
import sys, time
kind, url = sys.argv[1], sys.argv[2]
accel = sys.argv[3] if len(sys.argv) > 3 else "never"
t0 = time.monotonic()
import gi
if kind == "gtk3":
    gi.require_version("Gtk", "3.0"); gi.require_version("WebKit2", "4.1")
    from gi.repository import Gtk, WebKit2 as WK, GLib
else:
    gi.require_version("Gtk", "4.0"); gi.require_version("WebKit", "6.0")
    from gi.repository import Gtk, WebKit as WK, GLib
ms = lambda: int((time.monotonic() - t0) * 1000)
marks = {}
def done(*_):
    print(f"{kind} accel={accel}: import+init={marks.get('init')} committed={marks.get('committed')} finished={marks.get('finished')} ms", flush=True)
    if kind == "gtk3": Gtk.main_quit()
    else: loop.quit()
def on_load(view, ev):
    if ev == WK.LoadEvent.COMMITTED: marks["committed"] = ms()
    if ev == WK.LoadEvent.FINISHED:
        marks["finished"] = ms()
        GLib.timeout_add(1500, done)   # дать отрисоваться, затем выйти
view = WK.WebView()
s = view.get_settings()
pol = {"never": WK.HardwareAccelerationPolicy.NEVER, "always": WK.HardwareAccelerationPolicy.ALWAYS,
       "ondemand": getattr(WK.HardwareAccelerationPolicy, "ON_DEMAND", WK.HardwareAccelerationPolicy.ALWAYS)}[accel]
s.set_hardware_acceleration_policy(pol)
view.connect("load-changed", on_load)
if kind == "gtk3":
    win = Gtk.Window(); win.set_default_size(1280, 800); win.add(view); win.show_all()
else:
    win = Gtk.Window(); win.set_default_size(1280, 800); win.set_child(view); win.present()
marks["init"] = ms()
view.load_uri(url)
GLib.timeout_add(60000, done)
if kind == "gtk3":
    Gtk.main()
else:
    loop = GLib.MainLoop(); loop.run()
