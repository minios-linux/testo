#!/usr/bin/env python3
"""Deterministic UI-selector fixture for a disposable graphical guest."""
import json
import os
import pathlib
import gi
gi.require_version('Gtk', '3.0')
from gi.repository import Gdk, GLib, Gtk

state_path = pathlib.Path('/tmp/testo-ui-state.json')
state = {'clicked': 0, 'ready': False, 'origin': None}
window = Gtk.Window(title='Open UI detector fixture')
window.set_decorated(False)
window.set_default_size(500, 320)
window.set_resizable(False)
window.set_keep_above(True)
window.move(120, 110)
area = Gtk.DrawingArea()
area.set_can_focus(True)
area.add_events(Gdk.EventMask.BUTTON_PRESS_MASK | Gdk.EventMask.BUTTON_RELEASE_MASK)
window.add(area)

BUTTON = (250, 145, 170, 72)

def save():
    tmp = state_path.with_suffix('.tmp')
    tmp.write_text(json.dumps(state))
    tmp.replace(state_path)
def draw(widget, cr):
    cr.set_source_rgb(.10, .14, .20); cr.paint()
    cr.set_antialias(1)
    cr.select_font_face('DejaVu Sans'); cr.set_font_size(22)
    cr.set_source_rgb(.92, .92, .92)
    cr.move_to(45, 80); cr.show_text('PLAIN STATUS')
    x, y, w, h = BUTTON
    cr.set_source_rgb(.16, .56, .31); cr.rectangle(x, y, w, h); cr.fill()
    cr.set_source_rgb(.98, .98, .98); cr.set_font_size(28)
    cr.move_to(x + 31, y + 46); cr.show_text('LAUNCH')
    return False

def button_up(widget, event):
    if int(event.button) == 1:
        x, y, w, h = BUTTON
        if x <= event.x <= x+w and y <= event.y <= y+h:
            state['clicked'] += 1
            save()
    return True

def ready():
    area.grab_focus()
    origin = area.get_window().get_origin()
    state['origin'] = [origin[-2], origin[-1]]
    state['ready'] = True
    save()
    screenshot = os.environ.get('TESTO_UI_SCREENSHOT')
    if screenshot:
        pixbuf = Gdk.pixbuf_get_from_window(area.get_window(), 0, 0,
                                            area.get_allocated_width(), area.get_allocated_height())
        if pixbuf: pixbuf.savev(screenshot, 'png', [], [])
    return False
area.connect('draw', draw)
area.connect('button-release-event', button_up)
window.connect('destroy', Gtk.main_quit)
window.show_all()
GLib.timeout_add(150, ready)
Gtk.main()
