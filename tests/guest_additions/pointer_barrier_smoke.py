#!/usr/bin/env python3
"""Verify pre-click acknowledgement against the X11 server's button state."""
import argparse
import json
import pathlib
import shlex
import time
from vm_control import Guest

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--vm', required=True)
parser.add_argument('--uri', default='qemu:///session')
parser.add_argument('--output', type=pathlib.Path, required=True)
parser.add_argument('--confirm-disposable', action='store_true')
args = parser.parse_args()
if not args.confirm_disposable:
    parser.error('This test injects input; --confirm-disposable is required')
guest = Guest(args.vm, args.uri)
results = {}

def mask():
    source = """import ctypes as c
x=c.CDLL('libX11.so.6')
x.XOpenDisplay.argtypes=[c.c_char_p]; x.XOpenDisplay.restype=c.c_void_p
x.XDefaultRootWindow.argtypes=[c.c_void_p]; x.XDefaultRootWindow.restype=c.c_ulong
x.XQueryPointer.argtypes=[c.c_void_p,c.c_ulong,c.POINTER(c.c_ulong),c.POINTER(c.c_ulong),c.POINTER(c.c_int),c.POINTER(c.c_int),c.POINTER(c.c_int),c.POINTER(c.c_int),c.POINTER(c.c_uint)]
"""
    source += """d=x.XOpenDisplay(b':0'); assert d
r=c.c_ulong(); child=c.c_ulong(); rx=c.c_int(); ry=c.c_int(); wx=c.c_int(); wy=c.c_int(); m=c.c_uint()
assert x.XQueryPointer(d,x.XDefaultRootWindow(d),c.byref(r),c.byref(child),c.byref(rx),c.byref(ry),c.byref(wx),c.byref(wy),c.byref(m))
print(m.value)
"""
    return int(guest.execute('env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 python3 -c ' + shlex.quote(source)))

def expect(sock, status):
    frame = guest.receive(sock)
    assert frame.get('success') and frame.get('status') == status, frame
    return frame

def available(sock):
    guest.send(sock, {'method': 'check_avaliable', 'version': '3.6.8'})
    frame = guest.receive(sock)
    assert frame.get('success') and frame.get('result') == {}, frame

try:
    guest.input([guest.button('left', False), guest.button('right', False), guest.button('middle', False)])
    with guest.channel() as sock:
        available(sock)
        guest.send(sock, {'method': 'record', 'version': '3.6.8'})
        time.sleep(1.2)
        guest.input([{'type':'abs','data':{'axis':'x','value':19000}},
                     {'type':'abs','data':{'axis':'y','value':13000}}])
        time.sleep(.3)
        for down in (True, False):
            guest.input([guest.button('left', down)])
            expect(sock, 'match')
            before = mask() & 256
            assert bool(before) != down, ('click delivered before ready', down, before)
            time.sleep(.3)
            assert mask() & 256 == before
            guest.send(sock, {'status': 'ready'})
            event = expect(sock, 'pending')
            assert event['code'] == 272 and event['value'] == int(down), event
            time.sleep(.2)
            after = mask() & 256
            assert bool(after) == down, ('click not delivered after ready', down, after)
            results['press' if down else 'release'] = {'before_ready': before, 'after_ready': after}
        guest.input([guest.key('ctrl', True), guest.key('meta_l', True), guest.key('p', True)])
        for _ in range(16):
            if guest.receive(sock).get('status') == 'finished':
                break
        else:
            raise AssertionError('Recording did not finish')
        available(sock)
finally:
    guest.input([guest.button('left', False), guest.key('p', False),
                 guest.key('meta_l', False), guest.key('ctrl', False)])
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(results, indent=2) + '\n')
print('PASS: pointer press/release reach X11 only after ready')
