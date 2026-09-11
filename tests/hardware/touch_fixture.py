#!/usr/bin/env python3
"""Deterministic GTK touch sink for a disposable QEMU guest."""
import json
import pathlib
import gi
gi.require_version('Gtk', '3.0')
from gi.repository import Gdk, GLib, Gtk

state_path = pathlib.Path('/tmp/testo-touch-state.json')
state = {'ready': False, 'events': [], 'active': {}}
window = Gtk.Window(title='Touch test fixture')
window.set_decorated(False)
window.set_default_size(500, 360)
window.set_resizable(False)
window.set_keep_above(True)
window.move(100, 100)
area = Gtk.DrawingArea()
area.add_events(Gdk.EventMask.TOUCH_MASK)
window.add(area)

def save():
    tmp = state_path.with_suffix('.tmp')
    tmp.write_text(json.dumps(state))
    tmp.replace(state_path)

def touch(widget, event):
    names = {Gdk.EventType.TOUCH_BEGIN: 'begin', Gdk.EventType.TOUCH_UPDATE: 'update',
             Gdk.EventType.TOUCH_END: 'end', Gdk.EventType.TOUCH_CANCEL: 'cancel'}
    kind = names.get(event.type)
    if not kind:
        return False
    sequence = str(hash(event.get_event_sequence()))
    point = [round(event.x), round(event.y)]
    state['events'].append({'type': kind, 'sequence': sequence, 'point': point})
    if kind in ('begin', 'update'):
        state['active'][sequence] = point
    else:
        state['active'].pop(sequence, None)
    save()
    return True

def draw(widget, cr):
    cr.set_source_rgb(.12, .17, .24)
    cr.paint()
    cr.set_source_rgb(.25, .65, .35)
    cr.rectangle(30, 30, 440, 300)
    cr.fill()
    cr.set_source_rgb(1, 1, 1)
    cr.select_font_face('DejaVu Sans')
    cr.set_font_size(30)
    cr.move_to(145, 190)
    cr.show_text('TOUCH TARGET')
    return False

def ready():
    origin = area.get_window().get_origin()
    state['origin'] = [origin[-2], origin[-1]]
    state['ready'] = True
    save()
    return False

area.connect('touch-event', touch)
area.connect('draw', draw)
window.connect('destroy', Gtk.main_quit)
window.show_all()
GLib.timeout_add(100, ready)
Gtk.main()
