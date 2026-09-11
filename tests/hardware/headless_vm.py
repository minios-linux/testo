#!/usr/bin/python3
"""Non-graphical guest workflow in fresh BIOS/UEFI copies of a stopped base."""
import argparse
import base64
import hashlib
import json
import os
import pathlib
import struct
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
p.add_argument('--uefi', required=True, type=pathlib.Path)
p.add_argument('--ga-package', required=True, type=pathlib.Path)
p.add_argument('--output', required=True, type=pathlib.Path)
p.add_argument('--confirm-disposable', action='store_true')
a = p.parse_args()
if not a.confirm_disposable:
    p.error('--confirm-disposable is required')
os.environ['LC_ALL'] = 'C'
root = a.output.resolve()
root.mkdir(parents=True, exist_ok=False)
(root / 'share').mkdir()
base = Guest(a.base_vm)
assert base.virsh('domstate', a.base_vm).strip() == 'shut off'
original_xml = ET.fromstring(base.virsh('dumpxml', a.base_vm, '--inactive'))
disk = original_xml.find("devices/disk[@device='disk']/source").get('file')
assert pathlib.Path(disk).is_file()
seed = root / 'seed.qcow2'
subprocess.run(['qemu-img', 'create', '-f', 'qcow2', '-F', 'qcow2', '-b', disk, str(seed)], check=True)
prefix = 'headless-' + uuid.uuid4().hex[:10] + '-'
results = {'prefix': prefix, 'base_disk': disk, 'cases': [],
           'ga_package_sha256': hashlib.sha256(a.ga_package.read_bytes()).hexdigest()}
(root / 'ownership.json').write_text(json.dumps(results, indent=2))


def received(sock):
    response = Guest.receive(sock)
    assert response.get('success'), response
    return response


def execute(sock, command):
    Guest.send(sock, {'method': 'execute', 'version': '3.6.8', 'args': [command], 'vars': {}})
    stdout = bytearray()
    while True:
        response = received(sock)
        result = response['result']
        if 'stdout' in result:
            chunk = base64.b64decode(result['stdout'])
            assert chunk and chunk[-1] == 0, response
            stdout.extend(chunk[:-1])
        if result['status'] == 'finished':
            assert result['exit_code'] == 0, (command, result, bytes(stdout))
            return stdout.decode(errors='replace')


for mode in ('bios', 'uefi'):
    here = root / mode
    here.mkdir()
    selected = prefix + mode + '-'
    guest = Guest(selected + 'vm')
    record = {'mode': mode, 'prefix': selected}
    machine = 'machine vm {\n cpus: 2\n ram: 2Gb\n disk main: { source: ' + json.dumps(str(seed)) + ' }\n'
    if mode == 'uefi':
        machine += ' loader: ' + json.dumps(str(a.uefi)) + '\n'
    source = here / 'probe.testo'
    source.write_text(machine + '}\ntest headless { vm { start; repl; } }\n')
    cmd = [str(a.interpreter), 'run', str(source), '--user', '--prefix', selected,
           '--allowed-sharing-directory', str(root / 'share'), '--param', 'TESTO_SNAPSHOT_DEFAULT_POLICY', 'never']
    process = None
    try:
        for name, binary in [('fork', a.interpreter), ('reference', a.reference)]:
            if binary:
                with (here / (name + '-dry.log')).open('w') as log:
                    subprocess.run([str(binary), *cmd[1:], '--dry'], stdout=log, stderr=subprocess.STDOUT, check=True, timeout=30)
        with (here / 'testo.log').open('w') as log:
            process = subprocess.Popen(cmd + ['--assume-yes', '--report-folder', str(here / 'report'),
                                              '--junit-report', str(here / 'junit.xml')],
                                       stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
            end = time.monotonic() + 120
            while 'Entering REPL mode' not in (here / 'testo.log').read_text():
                assert process.poll() is None, (here / 'testo.log').read_text()
                assert time.monotonic() < end, 'Testo preparation timed out'
                time.sleep(0.2)
            xml = guest.virsh('dumpxml', guest.vm)
            (here / 'domain.xml').write_text(xml)
            tree = ET.fromstring(xml)
            record['platform'] = tree.find('os/type').attrib
            record['video'] = tree.find('devices/video/model').attrib
            if not any(c.find('target').get('name') == 'org.qemu.guest_agent.0' for c in tree.findall('devices/channel')):
                channel = here / 'qga.xml'
                channel.write_text('<channel type="unix"><target type="virtio" name="org.qemu.guest_agent.0"/></channel>')
                guest.virsh('attach-device', guest.vm, str(channel), '--live', '--config')
            end, sock = time.monotonic() + 150, None
            while sock is None:
                candidate = None
                try:
                    candidate = guest.channel()
                    candidate.settimeout(1)
                    guest.send(candidate, {'method': 'check_avaliable', 'version': '3.6.8'})
                    answer = received(candidate)
                    assert answer.get('result') == {}, answer
                    sock = candidate
                    record['guest_agent_version'] = answer.get('version')
                except (OSError, EOFError):
                    if candidate is not None:
                        candidate.close()
                    if time.monotonic() >= end:
                        raise
                    time.sleep(0.2)
            with sock:
                sock.settimeout(30)
                execute(sock, 'systemctl start qemu-guest-agent')
            deadline = time.monotonic() + 20
            while True:
                try:
                    guest.qga('guest-ping')
                    break
                except Exception:
                    if time.monotonic() >= deadline:
                        raise
                    time.sleep(0.2)
            guest.upload(str(a.ga_package), '/tmp/headless-ga.deb')
            installation = guest.execute('set -e; dpkg -i /tmp/headless-ga.deb; /usr/sbin/testo-guest-additions --version', timeout=60)
            (here / 'ga-install.log').write_text(installation)
            record['guest_agent_version'] = guest.execute('/usr/sbin/testo-guest-additions --version').strip()
            record['guest_binary_sha256'] = guest.execute('sha256sum /usr/sbin/testo-guest-additions').split()[0]
            with guest.channel() as sock:
                sock.settimeout(30)
                firmware_check = 'test -d /sys/firmware/efi' if mode == 'uefi' else 'test ! -d /sys/firmware/efi'
                identity = execute(sock, 'set -e; ' + firmware_check + '; printf "PID1="; cat /proc/1/comm; cat /etc/os-release')
                record['guest_identity'] = identity
                execute(sock, 'set -e; systemctl stop lightdm; for i in $(seq 1 50); do if ! pgrep -x Xorg >/dev/null; then exit 0; fi; sleep 0.1; done; exit 1')
                guest.send(sock, {'method': 'active_window', 'version': '3.6.8'})
                geometry = received(sock)
                assert all(geometry[k] == 0 for k in ('x', 'y', 'width', 'height')), geometry
                record['headless_geometry'] = {k: geometry[k] for k in ('x', 'y', 'width', 'height')}
                output = execute(sock, "printf 'headless-ready\\n'; test ! -S /tmp/.X11-unix/X0")
                assert output == 'headless-ready\n', repr(output)
                payload = bytes(range(256)) * 16
                guest.send(sock, {'method': 'copy_file', 'version': '3.6.8',
                                  'args': [{'path': '/tmp/headless-probe.bin', 'content': None}]})
                sock.sendall(struct.pack('<Q', len(payload)) + payload)
                received(sock)
                guest.send(sock, {'method': 'get_file_info', 'version': '3.6.8', 'args': {'path': '/tmp/headless-probe.bin'}})
                assert received(sock)['result']['size'] == len(payload)
                checksum = execute(sock, 'sha256sum /tmp/headless-probe.bin').split()[0]
                assert checksum == hashlib.sha256(payload).hexdigest()
                record['transferred_sha256'] = checksum
            process.stdin.close()
            assert process.wait(timeout=30) == 0
        record['passed'] = True
        print('PASS', mode, 'Linux guest execution and transfer without X11', flush=True)
    except Exception as error:
        record['passed'], record['error'] = False, str(error)
        print('FAILED', mode, str(error), flush=True)
    finally:
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
        with (here / 'cleanup.log').open('w') as log:
            cleaned = subprocess.run([str(a.interpreter), 'clean', '--user', '--prefix', selected, '--assume-yes'],
                                     stdout=log, stderr=subprocess.STDOUT, timeout=60)
        record['cleaned'] = cleaned.returncode == 0 and not any(n.startswith(selected) for n in base.virsh('list', '--all', '--name').splitlines())
        results['cases'].append(record)
        (root / 'RESULTS.json').write_text(json.dumps(results, indent=2) + '\n')
assert all(r['cleaned'] for r in results['cases']), 'Task VM resources remain'
seed.unlink()
results['base_preserved'] = base.virsh('domstate', a.base_vm).strip() == 'shut off' and pathlib.Path(disk).is_file()
(root / 'RESULTS.json').write_text(json.dumps(results, indent=2) + '\n')
assert results['base_preserved']
raise SystemExit(0 if all(r['passed'] for r in results['cases']) else 1)
