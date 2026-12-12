#!/usr/bin/env python3
# Калибровка тача ZH960 (GTK3 + pycairo, полноэкранно): 20 крестов, результат ~/zh960-calib-<время>.json (или $ZH960_CALIB_OUT),
# в конце на экране — средняя и максимальная ошибка касания в пикселях
import os, json, time, gi
gi.require_version('Gtk', '3.0')
from gi.repository import Gtk, Gdk, GLib
OUT = os.environ.get("ZH960_CALIB_OUT") or os.path.expanduser(time.strftime("~/zh960-calib-%Y%m%d-%H%M%S.json"))

FX = [0.03, 0.25, 0.5, 0.75, 0.97]
FY = [0.05, 0.35, 0.65, 0.95]
TARGETS = [(fx, fy) for fy in FY for fx in FX]

class App(Gtk.Window):
    def __init__(self):
        super().__init__(title='zh960-calib')
        self.fullscreen()
        self.da = Gtk.DrawingArea()
        self.da.add_events(Gdk.EventMask.BUTTON_PRESS_MASK | Gdk.EventMask.TOUCH_MASK)
        self.add(self.da)
        self.da.connect('draw', self.draw)
        self.da.connect('event', self.on_event)
        self.phase = 'intro'; self.ti = 0; self.res = {'targets': []}
        self.connect('destroy', Gtk.main_quit)

    def size(self):
        a = self.da.get_allocation(); return a.width, a.height

    def text(self, cr, s, y, size=30):
        w, h = self.size()
        cr.set_source_rgb(1, 1, 1); cr.select_font_face('DejaVu Sans'); cr.set_font_size(size)
        for i, line in enumerate(s.split('\n')):
            e = cr.text_extents(line); cr.move_to((w - e.width) / 2, y + i * size * 1.4); cr.show_text(line)

    def draw(self, wd, cr):
        w, h = self.size()
        cr.set_source_rgb(0, 0, 0); cr.paint()
        if self.phase == 'intro':
            self.text(cr, 'Калибровка тача\n\nПо очереди появятся 20 красных крестов.\nКасайтесь пальцем ТОЧНО центра каждого креста.\n\nКоснитесь экрана, чтобы начать', h * 0.25)
        elif self.phase == 'touch':
            fx, fy = TARGETS[self.ti]; x, y = fx * w, fy * h
            cr.set_source_rgb(1, 0.15, 0.15); cr.set_line_width(3)
            cr.move_to(x - 45, y); cr.line_to(x + 45, y); cr.move_to(x, y - 45); cr.line_to(x, y + 45); cr.stroke()
            cr.arc(x, y, 20, 0, 6.3); cr.stroke()
            self.text(cr, 'Крест %d из %d' % (self.ti + 1, len(TARGETS)), h * (0.5 if fy != 0.65 else 0.42))
        else:
            self.text(cr, 'Готово, спасибо!\n' + self.summary() + '\nОкно закроется само.', h * 0.4, 40)

    def summary(self):
        e = [((t['got'][0] - t['want'][0]) ** 2 + (t['got'][1] - t['want'][1]) ** 2) ** 0.5 for t in self.res['targets']]
        if not e:
            return ''
        return 'Ошибка касания: средняя %.0f px, максимальная %.0f px' % (sum(e) / len(e), max(e))

    def on_event(self, wd, ev):
        if ev.type not in (Gdk.EventType.BUTTON_PRESS, Gdk.EventType.TOUCH_BEGIN):
            return False
        if self.phase == 'intro':
            self.phase = 'touch'
        elif self.phase == 'touch':
            ok, x, y = ev.get_coords()
            w, h = self.size(); fx, fy = TARGETS[self.ti]
            self.res['targets'].append({'t': time.time(), 'want': [fx * w, fy * h], 'got': [x, y], 'size': [w, h]})
            self.ti += 1
            json.dump(self.res, open(OUT, 'w'), indent=1)
            if self.ti >= len(TARGETS):
                self.phase = 'done'; GLib.timeout_add(8000, Gtk.main_quit)
        self.da.queue_draw(); return True

App().show_all(); Gtk.main()
