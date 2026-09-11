#!/usr/bin/env python3
"""Record and replay only disposable Testo-owned VMs based on a stopped fixture."""
import argparse
import json
import os
import pathlib
import re
import shlex
import signal
import socket
import subprocess
import sys
import time
import uuid
import xml.etree.ElementTree as ET
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'guest_additions'))
from vm_control import Guest

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--base-vm', required=True)
parser.add_argument('--recorder', required=True, type=pathlib.Path)
parser.add_argument('--interpreter', required=True, type=pathlib.Path)
parser.add_argument('--reference', type=pathlib.Path)
parser.add_argument('--nn-fixture', required=True, type=pathlib.Path)
parser.add_argument('--ga-package', required=True, type=pathlib.Path)
parser.add_argument('--race-check', type=pathlib.Path)
parser.add_argument('--ga-regression', action='store_true')
parser.add_argument('--output', required=True, type=pathlib.Path)
parser.add_argument('--confirm-disposable', action='store_true')
args = parser.parse_args()
if not args.confirm_disposable:
    parser.error('--confirm-disposable is required')
os.environ['LC_ALL'] = 'C'
root = args.output.resolve()
root.mkdir(parents=True, exist_ok=False)
share = root / 'share'; share.mkdir()
project = share / 'project'; project.mkdir()
fixture = pathlib.Path(__file__).with_name('gtk_fixture.py').resolve()
token = 'rec-' + uuid.uuid4().hex[:10] + '-'
prefixes = []
results = {}
processes = []
guest = None
base = Guest(args.base_vm)
assert base.virsh('domstate',args.base_vm).strip() == 'shut off', 'Base VM must be stopped'
xml = ET.fromstring(base.virsh('dumpxml',args.base_vm,'--inactive'))
base_disk = xml.find("devices/disk[@device='disk']/source").get('file')
assert base_disk and pathlib.Path(base_disk).is_file()
seed=root/'seed.qcow2'
subprocess.run(['qemu-img','create','-f','qcow2','-F','qcow2','-b',base_disk,str(seed)],check=True)
(root / 'ownership.json').write_text(json.dumps({'prefix':token,'base_vm':args.base_vm,'base_disk':base_disk},indent=2))

def run(command, name, timeout=180):
    with (root/(name+'.log')).open('w') as log:
        result = subprocess.run([str(s) for s in command],stdout=log,stderr=subprocess.STDOUT,timeout=timeout)
    if result.returncode:
        raise RuntimeError(name+' failed: '+(root/(name+'.log')).read_text()[-9000:])

def machine():
    return ('machine vm {\n cpus: 2\n ram: 2Gb\n'
            ' disk main: { source: '+json.dumps(str(seed))+' }\n'
            ' video main: { adapter_type: "qxl" }\n}\n')

def testo(source,prefix,name,nn=None):
    command=[args.interpreter,'run',source,'--user','--prefix',prefix,
             '--allowed-sharing-directory',share,'--content-cksum-maxsize','1',
             '--param','TESTO_SNAPSHOT_DEFAULT_POLICY','never']
    run(command+['--dry'],name+'-dry',30)
    if args.reference:
        run([args.reference,*command[1:],'--dry'],name+'-reference-dry',30)
    prefixes.append(prefix)
    if nn: command += ['--nn-server',nn]
    command += ['--assume-yes','--report-folder',root/(name+'-report'),
                '--junit-report',root/(name+'.xml')]
    if not nn:
        run(command,name,300)
        return
    with (root/(name+'.log')).open('w') as log:
        proc=subprocess.Popen([str(x) for x in command],stdin=subprocess.PIPE,stdout=log,stderr=subprocess.STDOUT)
        processes.append(proc)
        deadline=time.monotonic()+150
        while 'Entering REPL mode' not in (root/(name+'.log')).read_text():
            assert proc.poll() is None,(root/(name+'.log')).read_text()
            if time.monotonic()>=deadline:raise AssertionError('Replay did not reach readiness barrier')
            time.sleep(.2)
        replay_guest=Guest(prefix+'vm')
        deadline=time.monotonic()+120
        while True:
            try:
                with replay_guest.channel() as sock:
                    sock.settimeout(2)
                    replay_guest.send(sock,{'method':'check_avaliable','version':'3.6.8'})
                    reply=replay_guest.receive(sock)
                    assert reply.get('success') and reply.get('result')=={},reply
                break
            except (OSError,EOFError):
                if time.monotonic()>=deadline:raise
                time.sleep(.5)
        proc.stdin.close()
        code=proc.wait(timeout=180)
    if code:raise RuntimeError(name+' failed: '+(root/(name+'.log')).read_text()[-9000:])

def state():
    return json.loads(guest.execute('cat /tmp/recorder-fixture-state.json'))

def wait_state(predicate,timeout=20):
    deadline=time.monotonic()+timeout
    last=None
    while time.monotonic()<deadline:
        try:
            last=state()
            if predicate(last): return last
        except (RuntimeError,ValueError) as error: last=str(error)
        time.sleep(.1)
    raise AssertionError(('GUI assertion timed out',last))

def keyboard_state():
    source = """import ctypes as c,json
x=c.CDLL('libX11.so.6');x.XOpenDisplay.argtypes=[c.c_char_p];x.XOpenDisplay.restype=c.c_void_p
x.XQueryKeymap.argtypes=[c.c_void_p,c.POINTER(c.c_ubyte)];x.XCloseDisplay.argtypes=[c.c_void_p]
d=x.XOpenDisplay(b':0');assert d
keys=(c.c_ubyte*32)();x.XQueryKeymap(d,keys);x.XCloseDisplay(d)
print(json.dumps([i for i in range(256) if keys[i//8] & (1<<(i%8))]))
"""
    return json.loads(guest.execute('env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 python3 -c '+shlex.quote(source)))

def clear_input():
    # Release each key separately: a single large PS/2 packet burst can leave
    # trailing releases undelivered. Verify the desktop state, not QMP success.
    for key in ('p','meta_l','ctrl','shift','a','b','c','d'):
        guest.input([guest.key(key,False)])
        time.sleep(.02)
    for button in ('left','right','middle'):
        guest.input([guest.button(button,False)])
    deadline=time.monotonic()+3
    while True:
        keys=keyboard_state()
        if not keys:return
        if time.monotonic()>=deadline:raise AssertionError(('Keys remained held after cleanup',keys))
        time.sleep(.05)

def start_app():
    clear_input()
    guest.execute('rm -f /tmp/recorder-fixture-state.json')
    command='env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 python3 /tmp/recorder-fixture.py'
    pid=int(guest.execute(command+' >/tmp/recorder-fixture.log 2>&1 </dev/null & echo $!').strip())
    ready=wait_state(lambda s:s.get('ready'))
    return pid,ready['origin']

def spawn_recorder(name,mode='coordinates',duration=120):
    output=project/(name+'.testo')
    log=(root/(name+'-recorder.log')).open('w')
    proc=subprocess.Popen([str(args.recorder),'--vm',guest.vm,'--user','--path',str(output),
        '--target-mode',mode,'--duration',str(duration)],stdout=log,stderr=subprocess.STDOUT)
    processes.append(proc)
    deadline=time.monotonic()+10
    while time.monotonic()<deadline:
        if proc.poll() is not None:
            log.close(); raise AssertionError((name,'recorder exited early',(root/(name+'-recorder.log')).read_text()))
        if 'Recording guest' in (root/(name+'-recorder.log')).read_text(): break
        time.sleep(.1)
    else: raise AssertionError('Recorder did not become ready')
    time.sleep(1)
    return proc,log,output

def stop_recording(proc):
    try:
        guest.input([guest.key('ctrl',True),guest.key('meta_l',True),guest.key('p',True)])
        relays_released()
        clear_input()
        return proc.wait(timeout=20)
    finally: clear_input()

def relays_released():
    deadline=time.monotonic()+5
    while time.monotonic()<deadline:
        count=guest.execute('grep -l "^testo-record-relay$" /sys/class/input/event*/device/name 2>/dev/null | wc -l').strip()
        if count == '0': return
        time.sleep(.1)
    raise AssertionError('Recording relays remained')

try:
    prepare=root/'prepare.testo'
    prepare.write_text(machine()+'test prepare { vm { start; repl; } }\n')
    capture_prefix=token+'capture-'
    command=[args.interpreter,'run',prepare,'--user','--prefix',capture_prefix,
             '--allowed-sharing-directory',share,'--content-cksum-maxsize','1',
             '--param','TESTO_SNAPSHOT_DEFAULT_POLICY','never']
    run(command+['--dry'],'prepare-dry',30)
    if args.reference:run([args.reference,*command[1:],'--dry'],'prepare-reference-dry',30)
    prefixes.append(capture_prefix)
    prepare_log=(root/'prepare.log').open('w')
    prep=subprocess.Popen([str(v) for v in command+['--assume-yes']],stdin=subprocess.PIPE,
                          stdout=prepare_log,stderr=subprocess.STDOUT)
    processes.append(prep)
    deadline=time.monotonic()+150
    while 'Entering REPL mode' not in (root/'prepare.log').read_text():
        assert prep.poll() is None,(root/'prepare.log').read_text()
        if time.monotonic()>=deadline:raise AssertionError('Testo preparation did not reach REPL')
        time.sleep(.2)
    guest=Guest(token+'capture-vm')
    assert guest.virsh('domstate',guest.vm).strip()=='running'
    current=ET.fromstring(guest.virsh('dumpxml',guest.vm))
    if not any(c.find('target').get('name')=='org.qemu.guest_agent.0' for c in current.findall('devices/channel')):
        channel=root/'qga.xml'
        channel.write_text('<channel type="unix"><target type="virtio" name="org.qemu.guest_agent.0"/></channel>')
        guest.virsh('attach-device',guest.vm,str(channel),'--live','--config')
    # Wait for boot readiness by protocol, rather than attempting exec immediately.
    deadline=time.monotonic()+120
    while True:
        probe=None
        try:
            probe=guest.channel();probe.settimeout(2)
            guest.send(probe,{'method':'check_avaliable','version':'3.6.8'})
            reply=guest.receive(probe)
            assert reply.get('success') and reply.get('result')=={},reply
            guest.send(probe,{'method':'get_tmp_dir','version':'3.6.8'})
            reply=guest.receive(probe)
            assert reply.get('success') and reply.get('result',{}).get('path'),reply
            break
        except (OSError,EOFError,AssertionError):
            if probe is not None:probe.close()
            if time.monotonic()>=deadline:raise
            time.sleep(.5)
    # Diagnostic control channel, independent of the GA being tested.
    with probe as sock:
        sock.settimeout(10)
        guest.send(sock,{'method':'execute','version':'3.6.8','args':['systemctl start qemu-guest-agent'],'vars':{}})
        while True:
            frame=guest.receive(sock)
            assert frame.get('success'),frame
            if frame['result']['status']=='finished':
                assert frame['result']['exit_code']==0,frame
                break
    deadline=time.monotonic()+60
    while True:
        try: guest.qga('guest-ping');break
        except Exception:
            if time.monotonic()>=deadline:raise
            time.sleep(.5)
    guest.upload(str(args.ga_package),'/tmp/recorder-ga.deb')
    guest.execute('dpkg -i /tmp/recorder-ga.deb',timeout=60)
    guest.upload(str(fixture),'/tmp/recorder-fixture.py')
    if args.race_check:
        run(['python3',fixture.parents[1]/'guest_additions/race_smoke.py','--vm',guest.vm,'--binary',args.race_check,'--output',root/'tsan.json','--confirm-disposable'],'tsan',100)
        results['race_detector']=json.loads((root/'tsan.json').read_text())
    size=guest.execute('env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 xrandr --current')
    match=re.search(r'current (\d+) x (\d+)',size);assert match,size
    width,height=map(int,match.groups())
    def move(x,y):
        guest.input([{'type':'abs','data':{'axis':'x','value':round(x*32767/(width-1))}},
                     {'type':'abs','data':{'axis':'y','value':round(y*32767/(height-1))}}])
        time.sleep(.1)
    captures=[]
    for n in range(3):
        begin=time.monotonic()
        with (root/('helper-'+str(n)+'.ppm')).open('wb') as image, (root/('helper-'+str(n)+'.log')).open('w') as log:
            capture=subprocess.run([str(args.recorder),'--capture-helper',guest.uri,guest.vm],stdout=image,stderr=log,timeout=20)
        assert capture.returncode==0,(root/('helper-'+str(n)+'.log')).read_text()
        captures.append({'seconds':time.monotonic()-begin,'bytes':(root/('helper-'+str(n)+'.ppm')).stat().st_size})
    results['screenshots']=captures
    print('PASS repeated screenshot capture',captures,flush=True)
    with socket.socket() as free:
        free.bind(('127.0.0.1',0));port=free.getsockname()[1]
    nn_log=(root/'nn-console.log').open('w')
    nn=subprocess.Popen([str(args.nn_fixture),str(port),str(root/'nn.log')],stdout=nn_log,stderr=subprocess.STDOUT)
    processes.append(nn)
    deadline=time.monotonic()+15
    while 'TEST_SERVER_READY' not in (root/'nn-console.log').read_text():
        assert nn.poll() is None,(root/'nn-console.log').read_text()
        if time.monotonic()>=deadline:raise AssertionError('NN fixture not ready')
        time.sleep(.1)
    for mode in ('coordinates','images'):
        pid,origin=start_app()
        proc,log,output=spawn_recorder(mode,mode)
        def click(x,y):
            before=state()['clicks'];move(origin[0]+x,origin[1]+y)
            guest.input([guest.button('left',True)])
            wait_state(lambda s:s.get('held') is not None)
            guest.input([guest.button('left',False)])
            wait_state(lambda s:s['clicks']==before+1)
        click(80,70)
        for n,key in enumerate(('a','b','c')):
            guest.input([guest.key(key,True),guest.key(key,False)])
            wait_state(lambda s:s['text']=='abc'[:n+1])
        guest.input([guest.key('shift',True),guest.key('d',True),guest.key('d',False),guest.key('shift',False)])
        wait_state(lambda s:s['text']=='abcD')
        click(480,195);wait_state(lambda s:s['applied']==1)
        move(origin[0]+80,origin[1]+300)
        guest.input([guest.button('left',True)]);wait_state(lambda s:s.get('drag') is not None)
        move(origin[0]+245,origin[1]+330)
        guest.input([guest.button('left',False)]);wait_state(lambda s:s['drag'].get('to') is not None)
        click(460,320)
        for name,expected in [('wheel-down',-1),('wheel-down',-2),('wheel-up',-1)]:
            guest.input([guest.button(name,True),guest.button(name,False)])
            wait_state(lambda s:s['scroll']==expected)
        final=state();(root/(mode+'-recorded-state.json')).write_text(json.dumps(final,indent=2))
        assert stop_recording(proc)==0,(root/(mode+'-recorder.log')).read_text()
        log.close();relays_released()
        assert output.is_file()
        if mode=='images': assert 'mouse move img ' in output.read_text()
        guest.execute('kill -TERM '+str(pid))
        # Replay the generated macro with the actual interpreter in another fresh VM.
        replay=project/(mode+'-replay.testo')
        startup='env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 python3 /tmp/recorder-fixture.py >/tmp/recorder-fixture.log 2>&1 </dev/null &'
        wait='for i in $(seq 1 200); do test -s /tmp/recorder-fixture-state.json && exit 0; sleep 0.1; done; exit 1'
        assertion="import json; s=json.load(open('/tmp/recorder-fixture-state.json')); assert s['text']=='abcD',s; assert s['applied']==1,s; assert s['scroll']==-1,s; assert s['clicks']==4,s; assert s['drag'] and abs(s['drag']['to'][0]-245)<=3 and abs(s['drag']['to'][1]-330)<=3,s; print(s)"
        replay.write_text('include '+json.dumps(output.name)+'\n'+machine()+'test replay { vm {\n start\n repl\n'
            +' copyto '+json.dumps(str(fixture))+' "/tmp/recorder-fixture.py"\n'
            +' exec bash '+json.dumps(startup)+' timeout 2m\n exec bash '+json.dumps(wait)+'\n'
            +' recording()\n exec bash '+json.dumps('python3 -c '+shlex.quote(assertion))+'\n} }\n')
        testo(replay,token+mode+'-','replay-'+mode,'127.0.0.1:'+str(port))
        results[mode]={'recorded_state':final,'scenario':str(output),'replayed':True}
        print('PASS record and replay',mode,flush=True)
    proc,log,output=spawn_recorder('cancelled')
    proc.send_signal(signal.SIGINT)
    assert proc.wait(timeout=10)==130
    log.close();assert not output.exists();relays_released()
    results['cancelled_without_output']=True
    duration=project/'expired.testo'
    run_result=subprocess.run([str(args.recorder),'--vm',guest.vm,'--user','--path',str(duration),
        '--duration','1','--target-mode','coordinates'],capture_output=True,text=True,timeout=10)
    assert run_result.returncode==124,run_result
    assert not duration.exists();relays_released()
    results['duration_without_output']=True
    print('PASS cancellation and duration cleanup',flush=True)
    if args.ga_regression:
        scripts=fixture.parents[1]/'guest_additions'
        input_fixture=root/'input-fixture'
        run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-O2','-static',scripts/'input_fixture.c','-o',input_fixture],'input-fixture-build')
        def ga_gate(label):
            run(['python3',scripts/'recording_smoke.py','--vm',guest.vm,'--confirm-disposable',
                 '--input-fixture',input_fixture,'--output',root/(label+'.json')],label,240)
            results[label]=json.loads((root/(label+'.json')).read_text())
            clear_input()
            print('PASS',label,flush=True)
        ga_gate('ga-systemd')
        try:
            guest.execute('set -e; systemctl stop testo-guest-additions; systemctl mask --runtime testo-guest-additions; /etc/init.d/testo-guest-additions start',timeout=20)
            ga_gate('ga-sysv-script')
            run(['python3',scripts/'service_smoke.py','--vm',guest.vm,'--confirm-disposable','--output',root/'ga-services.json'],'ga-services',120)
            results['ga-services']=json.loads((root/'ga-services.json').read_text())
        finally:
            guest.execute('set -e; /usr/sbin/testo-guest-additions stop; systemctl unmask --runtime testo-guest-additions; systemctl start testo-guest-additions',timeout=20)
    clear_input()
    prep.stdin.close()
    assert prep.wait(timeout=30)==0
    prepare_log.close()
finally:
    if guest:
        try:
            if guest.virsh('domstate',guest.vm).strip()=='running': clear_input()
        except Exception as error: results['input_cleanup_note']=str(error)
    for proc in processes:
        if proc.poll() is None:
            proc.terminate()
            try: proc.wait(timeout=5)
            except subprocess.TimeoutExpired: proc.kill();proc.wait(timeout=5)
    cleanup=[]
    for prefix in reversed(prefixes):
        try:
            run([args.interpreter,'clean','--user','--prefix',prefix,'--assume-yes'],'clean-'+prefix,60)
            remaining=base.virsh('list','--all','--name').splitlines()
            assert not any(name.startswith(prefix) for name in remaining)
            cleanup.append({'prefix':prefix,'removed':True})
        except Exception as error: cleanup.append({'prefix':prefix,'error':str(error)})
    results['cleanup']=cleanup
    if all(c.get('removed') for c in cleanup) and seed.exists():seed.unlink()
    results['base_preserved']=base.virsh('domstate',args.base_vm).strip()=='shut off' and pathlib.Path(base_disk).is_file()
    (root/'RESULTS.json').write_text(json.dumps(results,indent=2)+'\n')
    assert all(c.get('removed') for c in cleanup),cleanup
