#!/usr/bin/env python3
"""Acceptance checks for a disposable, genuinely SysV-booted Linux guest."""
import argparse
import base64
import hashlib
import json
import pathlib
import struct
import sys
import time
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from vm_control import Guest

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--vm', required=True)
p.add_argument('--output', required=True, type=pathlib.Path)
p.add_argument('--confirm-disposable', action='store_true')
a = p.parse_args()
if not a.confirm_disposable:
    p.error('--confirm-disposable is required')
guest = Guest(a.vm)
results = {}

def channel(timeout=10):
    sock = guest.channel()
    sock.settimeout(timeout)
    return sock
def execute(sock, command):
    guest.send(sock, {'method': 'execute', 'version': '3.6.8',
                      'args': [command], 'vars': {}})
    stdout, stderr = bytearray(), bytearray()
    while True:
        reply = guest.receive(sock)
        assert reply.get('success'), reply
        result = reply['result']
        for key, output in [('stdout', stdout), ('error', stderr)]:
            if key in result:
                data = base64.b64decode(result[key])
                assert data and data[-1] == 0, reply
                output.extend(data[:-1])
        if result['status'] == 'finished':
            return result['exit_code'], bytes(stdout), bytes(stderr)

def one(command, timeout=10):
    with channel(timeout) as sock:
        return execute(sock, command)

def availability(timeout=2):
    with channel(timeout) as sock:
        guest.send(sock, {'method': 'check_avaliable', 'version': '3.6.8'})
        reply = guest.receive(sock)
        assert reply.get('success') and reply.get('result') == {}, reply
        return reply
def wait_exec(command, predicate, seconds=25):
    end = time.monotonic() + seconds
    attempts, last = 0, None
    while time.monotonic() < end:
        attempts += 1
        try:
            value = one(command, 2)
            if predicate(value):
                return value, attempts
        except Exception as error:
            last = error
        time.sleep(.25)
    raise AssertionError(('guest service did not recover', command, last, attempts))

rc, out, err = one("printf 'PID1='; cat /proc/1/comm; printf 'RUNLEVEL='; runlevel; "
                   ". /etc/os-release; echo OS=$PRETTY_NAME; "
                   "/etc/init.d/testo-guest-additions status; echo STATUS_RC=$?")
identity = out.decode(errors='replace')
assert rc == 0 and 'PID1=init' in identity and 'RUNLEVEL=N 2' in identity, identity
assert 'Devuan GNU/Linux 6' in identity and 'RUNNING' in identity, identity
results['identity'] = identity

rc, out, err = one("for f in /proc/self/fd/*; do readlink \"$f\" || true; done")
assert rc == 0 and b'/dev/vport' not in out and b'/dev/virtio-ports' not in out, out
results['exec_does_not_inherit_vport'] = True
# Active desktop and 1 MiB transfer through the accepted agent.
end, geometry = time.monotonic() + 30, None
while time.monotonic() < end:
    with channel() as sock:
        guest.send(sock, {'method': 'active_window', 'version': '3.6.8'})
        reply = guest.receive(sock)
        assert reply.get('success'), reply
        geometry = {key: reply[key] for key in ('x', 'y', 'width', 'height')}
    if geometry['width'] and geometry['height']:
        break
    time.sleep(.5)
assert geometry and geometry['width'] and geometry['height'], geometry
results['active_window'] = geometry

payload = bytes(range(256)) * 4096
with channel() as sock:
    guest.send(sock, {'method': 'copy_file', 'version': '3.6.8',
                      'args': [{'path': '/tmp/sysv-smoke.bin', 'content': None}]})
    sock.sendall(struct.pack('<Q', len(payload)) + payload)
    assert guest.receive(sock).get('success')
    guest.send(sock, {'method': 'copy_files_out', 'version': '3.6.8',
                      'args': ['/tmp/sysv-smoke.bin', '/tmp/host-copy.bin']})
    assert guest.receive(sock).get('success')
    def raw(count):
        data = bytearray()
        while len(data) < count:
            part = sock.recv(count - len(data))
            assert part
            data.extend(part)
        return bytes(data)
    size, = struct.unpack('<Q', raw(8))
    assert size == len(payload) and raw(size) == payload
results['transfer_sha256'] = hashlib.sha256(payload).hexdigest()
# Record keyboard and pointer events, including the match/ready barrier.
with channel(8) as sock:
    guest.send(sock, {'method': 'record', 'version': '3.6.8'})
    time.sleep(.8)
    guest.input([guest.key('a', True)])
    time.sleep(.08)
    guest.input([guest.key('a', False)])
    guest.input([{'type': 'abs', 'data': {'axis': 'x', 'value': 12000}},
                 {'type': 'abs', 'data': {'axis': 'y', 'value': 12000}}])
    time.sleep(.15)
    guest.input([guest.button('left', True)])
    time.sleep(.15)
    guest.input([guest.button('left', False)])
    time.sleep(.1)
    guest.input([guest.key('ctrl', True), guest.key('meta_l', True), guest.key('p', True)])
    frames = []
    try:
        while True:
            reply = guest.receive(sock)
            assert reply.get('success'), reply
            frames.append(reply)
            if reply.get('status') == 'match':
                guest.send(sock, {'status': 'ready', 'version': '3.6.8'})
            if reply.get('status') == 'finished':
                break
    finally:
        guest.input([guest.key('p', False), guest.key('meta_l', False), guest.key('ctrl', False),
                     guest.button('left', False)])
    pending = [(f.get('type'), f.get('code'), f.get('value'))
               for f in frames if f.get('status') == 'pending']
    for event in [(0, 30, 1), (0, 30, 0), (1, 272, 1), (1, 272, 0)]:
        assert event in pending, (event, pending)
    guest.send(sock, {'method': 'check_avaliable', 'version': '3.6.8'})
    assert guest.receive(sock).get('success')
results['record'] = {'frames': len(frames),
                     'matches': sum(f.get('status') == 'match' for f in frames)}
# A malformed length/prefix must cause a bounded reset, not wedge the service.
with channel(2) as sock:
    sock.sendall(struct.pack('<I', 6) + b'Xstale')
value, attempts = wait_exec('printf recovered', lambda x: x[0] == 0 and x[1] == b'recovered', 15)
results['malformed_frame_recovery_attempts'] = attempts

# Real SysV restart/force-reload is launched from inside exec. The virtio fd
# must be CLOEXEC or the shell inherits it and the replacement daemon gets EBUSY.
for action in ('restart', 'force-reload'):
    before = int(one('cat /run/testo-guest-additions.pid')[1].strip())
    marker = 'sysv-smoke-' + action
    command = ("rm -f /run/{0}.rc /run/{0}.log; "
               "setsid sh -c 'sleep 1; /etc/init.d/testo-guest-additions {1} "
               ">/run/{0}.log 2>&1; echo $? >/run/{0}.rc' "
               "</dev/null >/dev/null 2>&1 &").format(marker, action)
    assert one(command)[0] == 0
    time.sleep(1.5)
    def changed(value):
        if value[0] != 0:
            return False
        lines = value[1].decode().splitlines()
        return len(lines) >= 2 and lines[0].isdigit() and int(lines[0]) != before and lines[1] == '0'
    value, attempts = wait_exec("cat /run/testo-guest-additions.pid; cat /run/%s.rc 2>/dev/null || true" % marker,
                                changed, 20)
    after = int(value[1].decode().splitlines()[0])
    rc, output, error = one("cat /run/%s.log; /etc/init.d/testo-guest-additions status; echo STATUS_RC=$?" % marker)
    assert rc == 0 and b'RUNNING' in output, (action, output, error)
    availability()
    results[action] = {'before': before, 'after': after, 'attempts': attempts,
                       'log': output.decode(errors='replace')}

a.output.parent.mkdir(parents=True, exist_ok=True)
a.output.write_text(json.dumps(results, indent=2) + '\n')
print(json.dumps(results, indent=2))
