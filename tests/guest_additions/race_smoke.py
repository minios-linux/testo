#!/usr/bin/env python3
"""Validate TSan and its intentional-race canary in a disposable guest."""
import argparse
import hashlib
import json
import pathlib
import uuid
from vm_control import Guest

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--vm', required=True)
parser.add_argument('--uri', default='qemu:///session')
parser.add_argument('--binary', required=True, type=pathlib.Path)
parser.add_argument('--output', required=True, type=pathlib.Path)
parser.add_argument('--confirm-disposable', action='store_true')
args = parser.parse_args()
if not args.confirm_disposable:
    parser.error('--confirm-disposable is required')
guest = Guest(args.vm,args.uri)
remote = '/tmp/ga-tsan-' + uuid.uuid4().hex
results = {'vm': args.vm, 'binary_sha256': hashlib.sha256(args.binary.read_bytes()).hexdigest(), 'checks': []}
try:
    guest.upload(str(args.binary),remote)
    guest.execute('chmod 700 ' + remote)
    for name, suffix in [('positive',''),('canary',' --canary')]:
        command = 'env TSAN_OPTIONS=halt_on_error=1:exitcode=66 ' + remote + suffix
        try:
            output = guest.execute(command,timeout=45)
            code = 0
        except RuntimeError as error:
            details = error.args[0]
            if not isinstance(details, tuple) or len(details) < 4:
                raise
            code = details[1].get('exitcode')
            output = details[2] + details[3]
        item = {'case': name, 'exit_code': code, 'output': output}
        results['checks'].append(item)
        if name == 'positive':
            assert code == 0 and 'PASS execution context and concurrent service locks' in output, item
        else:
            assert code == 66 and 'WARNING: ThreadSanitizer: data race' in output, item
        print('PASS', name, flush=True)
    results['passed'] = True
finally:
    try:
        guest.execute('rm -f ' + remote)
        results['guest_binary_removed'] = True
    finally:
        args.output.parent.mkdir(parents=True,exist_ok=True)
        args.output.write_text(json.dumps(results,indent=2)+'\n')
