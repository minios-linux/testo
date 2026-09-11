#!/usr/bin/env python3
"""Open UI selector acceptance in a disposable Testo-owned VM."""
import argparse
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
p.add_argument('--fixture', required=True, type=pathlib.Path)
p.add_argument('--output', required=True, type=pathlib.Path)
p.add_argument('--confirm-disposable', action='store_true')
a = p.parse_args()
if not a.confirm_disposable:
    p.error('--confirm-disposable is required')
os.environ['LC_ALL'] = 'C'
root = a.output.resolve(); root.mkdir(parents=True, exist_ok=False)
share = root / 'share'; share.mkdir()
base = Guest(a.base_vm)
assert base.virsh('domstate', a.base_vm).strip() == 'shut off'
xml = ET.fromstring(base.virsh('dumpxml', a.base_vm, '--inactive'))
base_disk = xml.find("devices/disk[@device='disk']/source").get('file')
assert pathlib.Path(base_disk).is_file()
seed = root / 'seed.qcow2'
subprocess.run(['qemu-img','create','-f','qcow2','-F','qcow2','-b',base_disk,str(seed)], check=True)
prefix = 'ui-open-' + uuid.uuid4().hex[:10] + '-'
guest = Guest(prefix + 'vm')
results = {'prefix': prefix, 'base_disk': base_disk}
scenario = root / 'ui.testo'
scenario.write_text(f'''machine vm {{
 cpus: 2
 ram: 2Gb
 disk main: {{ source: {json.dumps(str(seed))} }}
 video main: {{ adapter_type: "qxl" }}
}}
test probe {{ vm {{ start; repl; }} }}
''')
command = [str(a.interpreter),'run',str(scenario),'--user','--prefix',prefix,
           '--allowed-sharing-directory',str(share),'--param','TESTO_SNAPSHOT_DEFAULT_POLICY','never']
processes = []

def wait_marker(path, marker, seconds=150):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        text = path.read_text(errors='replace') if path.exists() else ''
        if marker in text: return text
        time.sleep(.1)
    raise AssertionError(('marker timeout', marker, text[-4000:]))
def ga_ready(seconds=150):
    end, last = time.monotonic() + seconds, None
    while time.monotonic() < end:
        try:
            with guest.channel() as sock:
                sock.settimeout(1)
                guest.send(sock, {'method':'check_avaliable','version':'3.6.8'})
                reply = guest.receive(sock)
                if reply.get('success') and reply.get('result') == {}: return reply
        except Exception as error: last = error
        time.sleep(.25)
    raise AssertionError(('GA not ready', last))

def repl(proc, log_path, action, expected_error=None, seconds=45):
    marker = 'UI_REPL_' + uuid.uuid4().hex
    before = log_path.stat().st_size if log_path.exists() else 0
    proc.stdin.write((action + '\nprint "' + marker + '"\n').encode())
    proc.stdin.flush()
    wait_marker(log_path, marker, seconds)
    segment = log_path.read_text(errors='replace')[before:]
    if expected_error:
        assert expected_error in segment, (action, segment[-5000:])
    else:
        assert 'Error while performing action' not in segment, (action, segment[-5000:])
    return segment

def state():
    code = "import json; print(json.dumps(json.load(open('/tmp/testo-ui-state.json'))))"
    marker = 'STATE_' + uuid.uuid4().hex
    with guest.channel() as sock:
        sock.settimeout(5)
        guest.send(sock, {'method':'execute','version':'3.6.8','args':['python3 -c '+json.dumps(code)],'vars':{}})
        output = bytearray()
        while True:
            reply = guest.receive(sock); assert reply.get('success'), reply
            result = reply['result']
            if 'stdout' in result:
                import base64
                data = base64.b64decode(result['stdout']); output.extend(data[:-1])
            if result['status'] == 'finished': break
    return json.loads(output.decode())
with socket.socket() as temporary:
    temporary.bind(('127.0.0.1', 0)); port = temporary.getsockname()[1]
nn_log = (root/'nn-console.log').open('w')
nn = subprocess.Popen([str(a.nn_fixture), str(port), str(root/'nn.log')],
                      stdout=nn_log, stderr=subprocess.STDOUT)
processes.append(nn)
wait_marker(root/'nn-console.log', 'TEST_SERVER_READY', 15)

# Reference grammar must accept the same public UI selector forms.
dry = root/'dry.testo'
dry.write_text(f'''machine vm {{
 cpus: 1
 ram: 256Mb
 disk main: {{ source: {json.dumps(str(seed))} }}
}}
test dry {{ vm {{
 wait ui "Arrow" timeout 1s
 wait ui "BidirectionalCounter" timeout 1s
 wait ui "ButtonAdd" timeout 1s
 wait ui "ButtonCloseRemove" timeout 1s
 wait ui "Checkbox_Active" timeout 1s
 wait ui "Checkbox_Inactive" timeout 1s
 wait ui "IconRefresh" timeout 1s
 wait ui "IconSearch" timeout 1s
 wait ui "TextButton" timeout 1s
 mouse move ui "TextButton".from_top(0) timeout 1s
 mouse lclick ui "TextButton".center() timeout 1s
 mouse wheel-up ui "TextButton" timeout 1s
}} }}
''')
for label, binary in [('fork',a.interpreter),('reference',a.reference)]:
    if binary:
        with (root/(label+'-dry.log')).open('w') as dry_log:
            subprocess.run([str(binary),'run',str(dry),'--dry','--user','--prefix',prefix+label+'-',
                            '--allowed-sharing-directory',str(share)], check=True,
                           stdout=dry_log, stderr=subprocess.STDOUT, timeout=30)
run_log = root/'run.log'
log = run_log.open('w')
proc = subprocess.Popen(command + ['--nn-server','127.0.0.1:'+str(port),'--assume-yes'],
                        stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
processes.append(proc)
try:
    wait_marker(run_log, 'Entering REPL mode', 150)
    ready = ga_ready()
    results['guest_agent_version'] = ready.get('version')
    repl(proc, run_log, 'copyto '+json.dumps(str(a.fixture))+' "/tmp/ui_fixture.py"')
    startup = 'rm -f /tmp/testo-ui-state.json; env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 python3 /tmp/ui_fixture.py >/tmp/ui-fixture.log 2>&1 </dev/null &'
    repl(proc, run_log, 'exec bash '+json.dumps(startup))
    wait = 'for i in $(seq 1 100); do test -s /tmp/testo-ui-state.json && exit 0; sleep .1; done; cat /tmp/ui-fixture.log; exit 1'
    repl(proc, run_log, 'exec bash '+json.dumps(wait))
    screenshot = root / 'fixture.ppm'
    subprocess.run(['virsh','-c','qemu:///session','screenshot',guest.vm,str(screenshot)],
                   check=True, stdout=(root/'screenshot.log').open('w'), stderr=subprocess.STDOUT, timeout=15)
    assert screenshot.is_file() and screenshot.stat().st_size > 0

    started = time.monotonic()
    repl(proc, run_log, 'wait ui "TextButton" timeout 20s', seconds=30)
    results['first_detection_seconds'] = time.monotonic() - started
    repl(proc, run_log, 'mouse move ui "TextButton".center() timeout 20s', seconds=30)
    repl(proc, run_log, 'mouse lclick ui "TextButton".center() timeout 20s', seconds=30)
    check = "python3 -c 'import json; s=json.load(open(\"/tmp/testo-ui-state.json\")); assert s[\"clicked\"]==1,s; print(s)'"
    repl(proc, run_log, 'exec bash '+json.dumps(check))
    results['clicked'] = 1
    # Wheel target means scroll-until-visible; an already visible UI object must complete without a scroll.
    repl(proc, run_log, 'mouse wheel-up ui "TextButton" timeout 5s scroll 1', seconds=15)
    results['wheel_target_visible'] = True
    segment = repl(proc, run_log, 'wait ui "NotAReferenceClass" timeout 1s',
                   expected_error='NotAReferenceClass type not presented in ui types recognition model', seconds=15)
    results['unknown_class_rejected'] = True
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
    with (root/'clean.log').open('w') as clean_log:
        cleaned = subprocess.run([str(a.interpreter),'clean','--user','--prefix',prefix,'--assume-yes'],
                                 stdout=clean_log, stderr=subprocess.STDOUT, timeout=60)
    remaining = base.virsh('list','--all','--name').splitlines()
    results['cleaned'] = cleaned.returncode == 0 and not any(x.startswith(prefix) for x in remaining)
    if results['cleaned'] and seed.exists(): seed.unlink()
    results['base_preserved'] = base.virsh('domstate',a.base_vm).strip() == 'shut off' and pathlib.Path(base_disk).is_file()
    (root/'RESULTS.json').write_text(json.dumps(results, indent=2) + '\n')
    assert results['cleaned'] and results['base_preserved'], results
print(json.dumps(results, indent=2))
