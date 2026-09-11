#!/usr/bin/env python3
"""Touch/multitouch gate for a disposable Testo-owned QEMU VM."""
import argparse
import base64
import json
import os
import pathlib
import socket
import subprocess
import sys
import time
import uuid
import xml.etree.ElementTree as ET
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'guest_additions'))
from vm_control import Guest

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--base-vm', required=True)
p.add_argument('--interpreter', required=True, type=pathlib.Path)
p.add_argument('--reference', type=pathlib.Path)
p.add_argument('--nn-fixture', required=True, type=pathlib.Path)
p.add_argument('--output', required=True, type=pathlib.Path)
p.add_argument('--confirm-disposable', action='store_true')
a = p.parse_args()
if not a.confirm_disposable:
    p.error('--confirm-disposable is required')
os.environ['LC_ALL'] = 'C'
root = a.output.resolve()
root.mkdir(parents=True, exist_ok=False)
share = root / 'share'; share.mkdir()
base = Guest(a.base_vm)
assert base.virsh('domstate', a.base_vm).strip() == 'shut off'
tree = ET.fromstring(base.virsh('dumpxml', a.base_vm, '--inactive'))
base_disk = tree.find("devices/disk[@device='disk']/source").get('file')
assert pathlib.Path(base_disk).is_file()
seed = root / 'seed.qcow2'
subprocess.run(['qemu-img','create','-f','qcow2','-F','qcow2','-b',base_disk,str(seed)], check=True)
prefix = 'touch-' + uuid.uuid4().hex[:10] + '-'
guest = Guest(prefix + 'vm')
results = {'prefix': prefix, 'base_disk': base_disk}
(root / 'ownership.json').write_text(json.dumps(results, indent=2) + '\n')
fixture = pathlib.Path(__file__).with_name('touch_fixture.py').resolve()
raw_probe = pathlib.Path(__file__).with_name('touch_evdev_probe.py').resolve()
check_direct = pathlib.Path(__file__).with_name('check_touch_state.py').resolve()
check_selector = pathlib.Path(__file__).with_name('check_touch_selector.py').resolve()
scenario = root / 'touch.testo'
scenario.write_text(f'''machine vm {{
 cpus: 2
 ram: 2Gb
 disk main: {{ source: {json.dumps(str(seed))} }}
 video main: {{ adapter_type: "qxl" }}
 multitouch: true
}}
test probe {{ vm {{ start; repl; }} }}
''')
command = [str(a.interpreter),'run',str(scenario),'--user','--prefix',prefix,
           '--allowed-sharing-directory',str(share),'--param','TESTO_SNAPSHOT_DEFAULT_POLICY','never']
processes = []
def wait_file_contains(path, needle, seconds=150):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        text = path.read_text(errors='replace') if path.exists() else ''
        if needle in text:
            return text
        time.sleep(.1)
    raise AssertionError(('timeout waiting for log marker', needle, text[-4000:]))

def ga_execute(command, timeout=20):
    with guest.channel() as sock:
        sock.settimeout(timeout)
        guest.send(sock, {'method':'execute','version':'3.6.8','args':[command],'vars':{}})
        output = bytearray()
        while True:
            reply = guest.receive(sock)
            assert reply.get('success'), reply
            result = reply['result']
            if 'stdout' in result:
                data = base64.b64decode(result['stdout'])
                assert data and data[-1] == 0, reply
                output.extend(data[:-1])
            if result['status'] == 'finished':
                assert result['exit_code'] == 0, (command, result, bytes(output))
                return output.decode(errors='replace')

def ga_ready(seconds=150):
    end, last = time.monotonic() + seconds, None
    while time.monotonic() < end:
        try:
            with guest.channel() as sock:
                sock.settimeout(1)
                guest.send(sock, {'method':'check_avaliable','version':'3.6.8'})
                reply = guest.receive(sock)
                if reply.get('success') and reply.get('result') == {}:
                    return reply
        except Exception as error:
            last = error
        time.sleep(.25)
    raise AssertionError(('GA did not become ready', last))

def repl(proc, log_path, action, expect_error=None, seconds=45):
    marker = 'REPL_' + uuid.uuid4().hex
    before = log_path.stat().st_size if log_path.exists() else 0
    proc.stdin.write((action + '\nprint "' + marker + '"\n').encode())
    proc.stdin.flush()
    wait_file_contains(log_path, marker, seconds)
    segment = log_path.read_text(errors='replace')[before:]
    if expect_error:
        assert expect_error in segment, (action, segment[-5000:])
    else:
        assert 'Error while performing action' not in segment, (action, segment[-5000:])
    return segment
with socket.socket() as temporary:
    temporary.bind(('127.0.0.1', 0)); port = temporary.getsockname()[1]
nn_log = (root / 'nn-console.log').open('w')
nn = subprocess.Popen([str(a.nn_fixture), str(port), str(root/'nn.log')],
                      stdout=nn_log, stderr=subprocess.STDOUT)
processes.append(nn)
wait_file_contains(root/'nn-console.log', 'TEST_SERVER_READY', 15)

# Both parsers must accept the public touch grammar before a VM is started.
for label, binary in [('fork', a.interpreter), ('reference', a.reference)]:
    if not binary:
        continue
    with (root/(label+'-dry.log')).open('w') as log:
        subprocess.run([str(binary), *command[1:], '--dry'], check=True,
                       stdout=log, stderr=subprocess.STDOUT, timeout=30)

run_log = root / 'run.log'
log = run_log.open('w')
proc = subprocess.Popen(command + ['--nn-server','127.0.0.1:'+str(port),'--assume-yes'],
                        stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
processes.append(proc)
try:
    wait_file_contains(run_log, 'Entering REPL mode', 150)
    availability = ga_ready()
    results['guest_agent_version'] = availability.get('version')
    xml = guest.virsh('dumpxml', guest.vm)
    (root/'domain.xml').write_text(xml)
    assert 'virtio-multitouch-pci' in xml, xml
    results['multitouch_device'] = True

    for source, target in [(raw_probe,'/tmp/touch-probe.py'),(fixture,'/tmp/touch_fixture.py'),
                           (check_direct,'/tmp/check_touch_state.py'),(check_selector,'/tmp/check_touch_selector.py')]:
        repl(proc, run_log, f'copyto {json.dumps(str(source))} {json.dumps(target)}')
    repl(proc, run_log, 'exec bash "modprobe virtio_input; cat /proc/bus/input/devices >/tmp/input-devices.txt"')
    repl(proc, run_log, 'copyfrom "/tmp/input-devices.txt" ' + json.dumps(str(root/'input-devices.txt')))
    devices = (root/'input-devices.txt').read_text(errors='replace')
    assert 'QEMU Virtio MultiTouch' in devices, devices

    repl(proc, run_log, 'exec bash "rm -f /tmp/touch-events.json /tmp/touch-events.ready; python3 /tmp/touch-probe.py /tmp/touch-events.json >/tmp/touch-probe.log 2>&1 &"')
    repl(proc, run_log, 'exec bash "for i in $(seq 1 100); do test -s /tmp/touch-events.ready && exit 0; sleep .1; done; cat /tmp/touch-probe.log; exit 1"')
    for action in ['touch tap 200 150','touch down id 0 250 200','touch down id 1 350 200',
                   'touch move id 0 270 220','touch up id 0','touch up id 1']:
        repl(proc, run_log, action)
    repl(proc, run_log, 'exec bash "for i in $(seq 1 160); do test -s /tmp/touch-events.json && exit 0; sleep .1; done; cat /tmp/touch-probe.log; exit 1"', seconds=25)
    repl(proc, run_log, 'copyfrom "/tmp/touch-events.json" ' + json.dumps(str(root/'events.json')))
    raw = json.loads((root/'events.json').read_text())
    assert raw['device'].startswith('/dev/input/event') and len(raw['events']) > 10, raw
    tracking = [e['value'] for e in raw['events'] if e['type'] == 3 and e['code'] == 57]
    assert any(v >= 0 for v in tracking) and -1 in tracking, tracking
    results['raw_evdev'] = {'device': raw['device'], 'events': len(raw['events']), 'tracking': tracking}

    start = 'rm -f /tmp/testo-touch-state.json; env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 python3 /tmp/touch_fixture.py >/tmp/touch-fixture.log 2>&1 </dev/null &'
    ready = 'for i in $(seq 1 100); do test -s /tmp/testo-touch-state.json && exit 0; sleep .1; done; cat /tmp/touch-fixture.log; exit 1'
    repl(proc, run_log, 'exec bash ' + json.dumps(start))
    repl(proc, run_log, 'exec bash ' + json.dumps(ready))
    for action in ['touch down id 0 200 180','touch down id 1 350 200',
                   'touch move id 0 260 220','touch move id 1 410 260',
                   'touch up id 0','touch up id 1','touch tap 250 200','touch swipe 350 250 left']:
        repl(proc, run_log, action)
    repl(proc, run_log, 'exec bash "python3 /tmp/check_touch_state.py"')
    results['direct_and_multitouch'] = True

    repl(proc, run_log, 'exec bash "pkill -f /tmp/touch_fixture.py || true; rm -f /tmp/testo-touch-state.json"')
    repl(proc, run_log, 'exec bash ' + json.dumps(start))
    repl(proc, run_log, 'exec bash ' + json.dumps(ready))
    repl(proc, run_log, 'touch tap js "return {x: 250, y: 200}" timeout 5s')
    repl(proc, run_log, 'touch swipe js "return {x: 350, y: 250}" timeout 5s right')
    repl(proc, run_log, 'exec bash "python3 /tmp/check_touch_selector.py"')
    results['selectable_targets'] = True

    before = json.loads(ga_execute('cat /tmp/testo-touch-state.json'))
    segment = repl(proc, run_log, 'touch tap js "throw ContinueError(\\\'wait\\\')" timeout 1s',
                   expect_error='Timeout', seconds=15)
    after = json.loads(ga_execute('cat /tmp/testo-touch-state.json'))
    assert len(after['events']) == len(before['events']), (before, after, segment)
    results['timeout_without_contact'] = True

    proc.stdin.close()
    assert proc.wait(timeout=30) == 0
    results['interpreter_exit'] = 0
finally:
    for child in processes:
        if child.poll() is None:
            child.terminate()
            try: child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill(); child.wait(timeout=5)
    log.close(); nn_log.close()
    cleaned = subprocess.run([str(a.interpreter),'clean','--user','--prefix',prefix,'--assume-yes'],
                             stdout=(root/'clean.log').open('w'), stderr=subprocess.STDOUT, timeout=60)
    remaining = base.virsh('list','--all','--name').splitlines()
    results['cleaned'] = cleaned.returncode == 0 and not any(name.startswith(prefix) for name in remaining)
    if results['cleaned'] and seed.exists():
        seed.unlink()
    results['base_preserved'] = base.virsh('domstate', a.base_vm).strip() == 'shut off' and pathlib.Path(base_disk).is_file()
    (root/'RESULTS.json').write_text(json.dumps(results, indent=2) + '\n')
    assert results['cleaned'] and results['base_preserved'], results
print(json.dumps(results, indent=2))
