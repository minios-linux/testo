#!/usr/bin/python3
"""Qualify local MiniOS XFCE video choices without changing interpreter defaults."""
import argparse
import concurrent.futures
import hashlib
import json
import os
import pathlib
import subprocess
import time
import uuid
import xml.etree.ElementTree as ET

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--iso', action='append', required=True, type=pathlib.Path)
p.add_argument('--interpreter', required=True, type=pathlib.Path)
p.add_argument('--reference', type=pathlib.Path)
p.add_argument('--uefi', required=True, type=pathlib.Path)
p.add_argument('--output', required=True, type=pathlib.Path)
p.add_argument('--jobs', type=int, choices=(1, 2), default=2)
p.add_argument('--platform', choices=('default', 'q35-native'), default='default')
p.add_argument('--adapters', nargs='+', choices=('default', 'qxl', 'virtio'), default=['default', 'qxl', 'virtio'])
p.add_argument('--boot-wait', type=int, default=80)
p.add_argument('--scope', choices=('all', 'graphical', 'lifecycle'), default='all')
p.add_argument('--confirm-disposable', action='store_true')
a = p.parse_args()
if not a.confirm_disposable:
    p.error('--confirm-disposable is required')
if not 30 <= a.boot_wait <= 180:
    p.error('boot wait must be 30..180 seconds')
os.environ['LC_ALL'] = 'C'
root = a.output.resolve()
root.mkdir(parents=True, exist_ok=False)
token = 'video-' + uuid.uuid4().hex[:10] + '-'
isos = []
for path in a.iso:
    path = path.resolve(strict=True)
    if not str(path).startswith('/build/minios-live/build/iso/'):
        p.error('Only local workspace ISO artifacts are accepted by this fixture')
    checksum = hashlib.file_digest(path.open('rb'), 'sha256').hexdigest()
    manifest = pathlib.Path(str(path) + '.sha256')
    if manifest.exists():
        assert manifest.read_text().split()[0] == checksum, path
    isos.append({'path': str(path), 'sha256': checksum})
firmware = a.uefi.resolve(strict=True)
metadata = {'prefix': token, 'isos': isos, 'firmware': str(firmware),
            'firmware_sha256': hashlib.sha256(firmware.read_bytes()).hexdigest(),
            'interpreter_sha256': hashlib.sha256(a.interpreter.read_bytes()).hexdigest(),
            'scope': 'Two guest boot modes; no global defaults, source images or host devices changed',
            'platform_mode': a.platform, 'harness_sha256': hashlib.sha256(pathlib.Path(__file__).read_bytes()).hexdigest()}
(root / 'input.json').write_text(json.dumps(metadata, indent=2) + '\n')
virsh = ['virsh', '-c', 'qemu:///session']

def command(args, output, timeout=30):
    with output.open('w') as log:
        result = subprocess.run([str(s) for s in args], stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
    return result.returncode

def prepare_q35(prefix, here):
    # Test-only profile: Q35 is not advertised as ordinary language syntax.
    name = prefix + 'vm'
    state = subprocess.check_output(virsh + ['domstate', name], text=True).strip()
    if state != 'shut off':
        raise RuntimeError('Native profile must be applied before VM startup')
    xml = subprocess.check_output(virsh + ['dumpxml', name, '--inactive'], text=True)
    tree = ET.fromstring(xml)
    assert tree.findtext('name') == name and name.startswith(token)
    tree.find('os/type').set('machine', 'q35')
    devices = tree.find('devices')
    for controller in list(devices.findall('controller')):
        if controller.get('type') in ('pci', 'ide'):
            devices.remove(controller)
    ET.SubElement(devices, 'controller', {'type': 'pci', 'index': '0', 'model': 'pcie-root'})
    ET.SubElement(devices, 'controller', {'type': 'sata', 'index': '0'})
    for parent in tree.iter():
        for child in list(parent):
            if child.tag == 'address':
                parent.remove(child)
    for index, disk in enumerate(devices.findall('disk')):
        target = disk.find('target')
        if target.get('bus') != 'ide':
            raise RuntimeError('This fixture expects fresh IDE disks only')
        target.set('bus', 'sata')
        target.set('dev', 'sd' + chr(ord('a') + index))
    profile = here / 'native-q35.xml'
    profile.write_text(ET.tostring(tree, encoding='unicode'))
    if command(virsh + ['define', profile], here / 'native-define.log'):
        raise RuntimeError('Native Q35 profile was rejected; see native-define.log')

def run_case(case):
    label, iso, firmware_mode, adapter = case
    here = root / label
    here.mkdir()
    share = here / 'share'
    share.mkdir()
    prefix = token + label + '-'
    result = {'label': label, 'prefix': prefix, 'firmware': firmware_mode,
              'adapter': adapter, 'iso': iso, 'graphical_workflow': iso is not None}
    machine = 'machine vm {\n cpus: 2\n ram: 2Gb\n disk main: { size: 64Mb }\n'
    if iso:
        machine += ' iso: { source: ' + json.dumps(iso) + ' }\n'
    if firmware_mode == 'uefi':
        machine += ' loader: ' + json.dumps(str(firmware)) + '\n'
    if adapter != 'default':
        machine += ' video main: { adapter_type: ' + json.dumps(adapter) + ' }\n'
    machine += '}\n'
    marker = 'VIDEO_' + uuid.uuid4().hex[:10]
    if iso:
        shell = "clear; printf '%s%s\\n' VIDEO_ " + marker[6:] + "; if test -d /sys/firmware/efi; then printf '%s%s\\n' FW_ UEFI; else printf '%s%s\\n' FW_ BIOS; fi; printf 'PID1:%s\\n' \"$(cat /proc/1/comm)\""
        actions = ('start\n sleep ' + str(a.boot_wait) + 's\n screenshot "before.png"\n'
                   ' press LEFTCTRL+LEFTALT+T\n sleep 2s\n type ' + json.dumps(shell) + '\n press ENTER\n'
                   ' wait ' + json.dumps(marker) + ' timeout 30s\n'
                   ' wait "FW_' + firmware_mode.upper() + '" timeout 10s\n'
                   ' screenshot "after.png"\n')
    else:
        # Deliberately no OS and no graphical assertions: lifecycle-only control.
        actions = 'start\n sleep 2s\n stop\n start\n sleep 2s\n stop\n'
    if a.platform == 'q35-native':
        actions = 'repl\n' + actions
    source = here / 'probe.testo'
    source.write_text(machine + 'test probe { vm {\n' + actions + '} }\n')
    cmd = [a.interpreter, 'run', source, '--user', '--prefix', prefix,
           '--allowed-sharing-directory', share, '--param', 'TESTO_SNAPSHOT_DEFAULT_POLICY', 'never']
    proc = None
    try:
        result['dry_exit'] = command(cmd + ['--dry'], here / 'dry.log')
        if a.reference:
            result['reference_dry_exit'] = command([a.reference, *cmd[1:], '--dry'], here / 'reference-dry.log')
        if result['dry_exit'] or result.get('reference_dry_exit', 0):
            result['status'] = 'PARSER_REJECTED'
            return result
        with (here / 'run.log').open('w') as log:
            proc = subprocess.Popen([str(s) for s in cmd + ['--assume-yes', '--report-folder', here / 'report',
                                                           '--junit-report', here / 'junit.xml']],
                                    stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
            if a.platform == 'q35-native':
                until = time.monotonic() + 60
                while 'Entering REPL mode' not in (here / 'run.log').read_text():
                    if proc.poll() is not None or time.monotonic() >= until:
                        raise RuntimeError('Testo did not reach pre-start profile barrier')
                    time.sleep(0.1)
                prepare_q35(prefix, here)
                proc.stdin.close()
            end = time.monotonic() + a.boot_wait + 120
            saved = False
            while proc.poll() is None and time.monotonic() < end:
                if not saved:
                    xml = subprocess.run(virsh + ['dumpxml', prefix + 'vm'], capture_output=True, text=True)
                    if xml.returncode == 0:
                        (here / 'domain.xml').write_text(xml.stdout)
                        tree = ET.fromstring(xml.stdout)
                        result['platform'] = tree.find('os/type').attrib
                        model = tree.find('devices/video/model')
                        result['video'] = model.attrib if model is not None else None
                        saved = True
                time.sleep(0.2)
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=10)
                result['status'] = 'HARNESS_TIMEOUT'
            else:
                result['run_exit'] = proc.returncode
                result['status'] = 'PASS' if proc.returncode == 0 else 'FAILED'
    except Exception as error:
        result['status'], result['error'] = 'ERROR', str(error)
    finally:
        if proc is not None and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=5)
        result['cleanup_exit'] = command([a.interpreter, 'clean', '--user', '--prefix', prefix, '--assume-yes'], here / 'cleanup.log', 60)
        remaining = subprocess.check_output(virsh + ['list', '--all', '--name'], text=True).splitlines()
        result['cleaned'] = result['cleanup_exit'] == 0 and not any(n.startswith(prefix) for n in remaining)
        (here / 'RESULT.json').write_text(json.dumps(result, indent=2) + '\n')
        print(result['label'], result.get('status'), 'cleaned=' + str(result['cleaned']), flush=True)
    return result

cases = []
if a.scope in ('all', 'graphical'):
    for n, iso in enumerate(isos):
        for mode in ('bios', 'uefi'):
            for adapter in a.adapters:
                cases.append((str(n) + '-' + mode + '-' + adapter, iso['path'], mode, adapter))
if a.scope in ('all', 'lifecycle'):
    for mode in ('bios', 'uefi'):
        cases.append(('lifecycle-' + mode, None, mode, 'default'))
with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
    results = list(pool.map(run_case, cases))
(root / 'RESULTS.json').write_text(json.dumps({'input': metadata, 'cases': results}, indent=2) + '\n')
assert all(r.get('cleaned') for r in results), 'Task resources remain'
# A qualification matrix records negative cases; they are not converted to passes.
raise SystemExit(0 if all(r.get('status') == 'PASS' for r in results) else 1)
