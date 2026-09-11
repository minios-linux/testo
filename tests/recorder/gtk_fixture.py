#!/usr/bin/env python3
"""Deterministic test window; run only in a disposable integration guest."""
import argparse
import json
import pathlib
import re
import subprocess
import gi
import cairo
gi.require_version('Gtk', '3.0')
from gi.repository import Gdk, GLib, Gtk

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--state', default='/tmp/recorder-fixture-state.json')
args = parser.parse_args()
state_path = pathlib.Path(args.state)
state = {'text': '', 'applied': 0, 'clicks': 0, 'scroll': 0, 'keys': 0, 'drag': None, 'ready': False}
window = Gtk.Window(title='Recorder test fixture')
window.set_decorated(False)
window.set_default_size(640, 420)
window.set_resizable(False)
window.set_keep_above(True)
window.move(100, 100)
area = Gtk.DrawingArea()
area.set_can_focus(True)
area.add_events(Gdk.EventMask.BUTTON_PRESS_MASK | Gdk.EventMask.BUTTON_RELEASE_MASK |
                Gdk.EventMask.KEY_PRESS_MASK | Gdk.EventMask.SCROLL_MASK)
window.add(area)
dragging = False
marker = [80, 300]
press = None

def save():
    temporary = state_path.with_suffix('.tmp')
    temporary.write_text(json.dumps(state))
    temporary.replace(state_path)

def draw(widget, cr):
    # Pin rasterization in this deterministic fixture. Desktop XSettings may
    # still change antialias/hint defaults while another test guest boots.
    font_options = cairo.FontOptions()
    font_options.set_antialias(cairo.ANTIALIAS_GRAY)
    font_options.set_hint_style(cairo.HINT_STYLE_FULL)
    font_options.set_hint_metrics(cairo.HINT_METRICS_ON)
    cr.set_font_options(font_options)
    cr.set_source_rgb(.12, .17, .24)
    cr.paint()
    def rectangle(x, y, w, h, color):
        cr.set_source_rgb(*color); cr.rectangle(x, y, w, h); cr.fill()
    def label(x, y, text, size=20):
        cr.set_source_rgb(.96,.96,.96); cr.select_font_face('DejaVu Sans'); cr.set_font_size(size)
        cr.move_to(x,y); cr.show_text(text)
    rectangle(30,30,580,90,(.22,.28,.34))
    label(45,55,'TYPE HERE',14)
    label(45,93,state['text'])
    rectangle(390,155,190,80,(.20,.55,.33))
    for i in range(8): rectangle(395+i*23,160,10,8,(.75,.3,.12))
    label(422,205,'APPLY',28)
    label(35,190,'Recorder fixture',18)
    label(35,224,'No hover animation',14)
    rectangle(330,270,270,105,(.36,.28,.48))
    label(365,325,'SCROLL',28)
    rectangle(35,265,270,115,(.19,.28,.32))
    rectangle(marker[0]-18,marker[1]-18,36,36,(.9,.55,.13))
    label(marker[0]-12,marker[1]+7,'+',24)
    label(35,408,'State is asserted through an independent JSON file.',13)
    return False

def button_down(widget, event):
    global dragging, press
    area.grab_focus()
    press = [round(event.x),round(event.y),int(event.button)]
    state['held'] = press
    if event.button == 1 and abs(event.x-marker[0])<=18 and abs(event.y-marker[1])<=18:
        dragging = True
        state['drag'] = {'from': marker[:], 'to': None}
    save()
    return True

def button_up(widget, event):
    global dragging, press
    if event.button == 1:
        state['clicks'] += 1
        if dragging:
            marker[:] = [round(event.x),round(event.y)]
            state['drag']['to'] = marker[:]
            dragging = False
        elif press and 390<=press[0]<=580 and 155<=press[1]<=235 and 390<=event.x<=580 and 155<=event.y<=235:
            state['applied'] += 1
    press = None
    state['held'] = None
    save(); area.queue_draw()
    return True

def key_down(widget, event):
    state.setdefault('key_events', []).append({'key': Gdk.keyval_name(event.keyval), 'code': event.hardware_keycode, 'modifiers': int(event.state)})
    save()
    if event.state & (Gdk.ModifierType.CONTROL_MASK | Gdk.ModifierType.MOD4_MASK):
        return False
    code = Gdk.keyval_to_unicode(event.keyval)
    if code >= 32 and code != 127:
        state['text'] += chr(code)
        state['keys'] += 1
    save(); area.queue_draw()
    return True

def scroll(widget, event):
    if event.direction == Gdk.ScrollDirection.UP: state['scroll'] += 1
    if event.direction == Gdk.ScrollDirection.DOWN: state['scroll'] -= 1
    save()
    return True

def ready():
    area.grab_focus()
    origin = area.get_window().get_origin()
    state['origin'] = [origin[-2],origin[-1]]
    state['ready'] = True
    save()
    return False

area.connect('draw', draw)
area.connect('button-press-event', button_down)
area.connect('button-release-event', button_up)
area.connect('key-press-event', key_down)
area.connect('scroll-event', scroll)
def focus_lost(*args):
    state['focus_losses'] = state.get('focus_losses', 0)+1
    try:
        root_property = subprocess.check_output(['xprop','-root','_NET_ACTIVE_WINDOW'],text=True,timeout=2)
        match = re.search(r'0x[0-9a-fA-F]+',root_property)
        state.setdefault('focus_targets', []).append(subprocess.check_output(
            ['xprop','-id',match.group(0),'WM_CLASS','_NET_WM_NAME'],text=True,timeout=2) if match else root_property)
    except Exception as error:
        state.setdefault('focus_targets', []).append(str(error))
    save()
    return False
window.connect('focus-out-event', focus_lost)
window.connect('destroy', Gtk.main_quit)
# Mapping before the desktop's window manager starts can lose keyboard focus
# during reparenting. Establish the actual EWMH readiness condition first.
wm_attempts = 0
def wait_for_window_manager():
    global wm_attempts
    wm_attempts += 1
    try:
        wm = subprocess.check_output(['xprop','-root','_NET_SUPPORTING_WM_CHECK'],text=True,timeout=1)
        match = re.search(r'0x[0-9a-fA-F]+',wm)
        if match and int(match.group(0),16):
            state['window_manager'] = wm.strip()
            window.show_all()
            window.present()
            GLib.timeout_add(500,ready)
            return False
    except Exception:
        pass
    if wm_attempts >= 200:
        Gtk.main_quit()
        return False
    return True
GLib.timeout_add(100,wait_for_window_manager)
Gtk.main()
