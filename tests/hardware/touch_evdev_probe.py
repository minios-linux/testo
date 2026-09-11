#!/usr/bin/env python3
"""Read one disposable VM's virtio multitouch evdev stream."""
import json
import os
import pathlib
import select
import struct
import sys
import time

out = pathlib.Path(sys.argv[1])
devices = pathlib.Path('/proc/bus/input/devices').read_text(errors='replace').split('\n\n')
path = None
for block in devices:
    if 'Multitouch' not in block and 'multitouch' not in block.lower():
        continue
    for line in block.splitlines():
        if line.startswith('H: Handlers='):
            handlers = line.split('=', 1)[1].split()
            event = next((x for x in handlers if x.startswith('event')), None)
            if event:
                path = '/dev/input/' + event
                break
    if path:
        break
if not path:
    raise SystemExit('virtio multitouch evdev device not found')
fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_CLOEXEC)
record = {'device': path, 'events': []}
try:
    poller = select.poll()
    poller.register(fd, select.POLLIN | select.POLLERR | select.POLLHUP)
    out.with_suffix('.ready').write_text(path + '\n')
    deadline = time.monotonic() + 8
    frame = struct.Struct('llHHi')
    while time.monotonic() < deadline and len(record['events']) < 256:
        if not poller.poll(100):
            continue
        while True:
            try:
                data = os.read(fd, frame.size * 32)
            except BlockingIOError:
                break
            if not data:
                deadline = 0
                break
            usable = len(data) - len(data) % frame.size
            for offset in range(0, usable, frame.size):
                sec, usec, etype, code, value = frame.unpack_from(data, offset)
                record['events'].append({'type': etype, 'code': code, 'value': value})
finally:
    os.close(fd)
out.write_text(json.dumps(record, indent=2) + '\n')
