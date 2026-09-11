#!/usr/bin/env python3
"""Offline recorder CLI and cross-parser checks; never starts a VM."""
import argparse
import json
import pathlib
import subprocess
import tempfile

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--recorder', required=True)
p.add_argument('--interpreter', action='append', default=[])
a = p.parse_args()
def event(code, value, t=0, kind=0):
    return {'milliseconds': t, 'frame': {'success': True, 'status': 'pending', 'type': kind, 'code': code, 'value': value}}
with tempfile.TemporaryDirectory(prefix='recorder-cli-') as root:
    root = pathlib.Path(root)
    data = {'format': 1, 'complete': True, 'events': [event(29,1), event(30,1), event(30,2,200), event(30,0,250), event(29,0,260),
        {'milliseconds': 300, 'frame': {'success': True, 'status': 'match', 'x': 50, 'y': 60}},
        event(272,1,310,1), event(272,0,340,1), event(8,-2,350,1),
        event(29,1,400), event(125,1,410), event(25,1,420)]}
    (root/'events.json').write_text(json.dumps(data))
    cmd = [a.recorder, '--events', str(root/'events.json'), '--path', str(root/'recording.testo')]
    subprocess.run(cmd, check=True, timeout=15)
    text = (root/'recording.testo').read_text()
    assert 'hold LEFTCTRL' in text and 'press A' in text and 'mouse hold lbtn' in text
    assert 'META' not in text and 'press P' not in text
    old = (root/'recording.testo').read_bytes()
    assert subprocess.run(cmd, capture_output=True, timeout=10).returncode != 0
    assert (root/'recording.testo').read_bytes() == old
    for flags in [[], ['--duration', '0'], ['--wat'], ['--vm', 'x', '--path', str(root/'new.testo'), '--uri', 'qemu+ssh://other/system']]:
        assert subprocess.run([a.recorder, *flags], capture_output=True, timeout=10).returncode != 0
    data['complete'] = False
    (root/'bad.json').write_text(json.dumps(data))
    assert subprocess.run([a.recorder, '--events', str(root/'bad.json'), '--path', str(root/'bad.testo')], capture_output=True, timeout=10).returncode != 0
    assert not (root/'bad.testo').exists()
    assert not list(root.glob('.*.tmp'))
    wrapper = '''include "recording.testo"
machine vm {
    cpus: 1
    ram: 256Mb
    disk main: { size: 64Mb }
}
test replay {
    vm { start; recording(); }
}
'''
    (root/'wrapper.testo').write_text(wrapper)
    (root/'share').mkdir()
    for interpreter in a.interpreter:
        result = subprocess.run([interpreter, 'run', str(root/'wrapper.testo'), '--dry', '--user', '--prefix', 'recorder-cli-dry-',
            '--allowed-sharing-directory', str(root/'share')], capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, (interpreter, result.stdout, result.stderr)
        print('PASS parser', interpreter)
print('PASS offline CLI, no-clobber output, invalid arguments and incomplete-session rejection')
