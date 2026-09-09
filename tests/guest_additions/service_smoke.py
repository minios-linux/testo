#!/usr/bin/env python3
"""Verify real SysV restarts in an explicitly selected disposable guest."""
import argparse
import json
import pathlib
import time
from vm_control import Guest

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--vm", required=True)
parser.add_argument("--confirm-disposable", action="store_true")
parser.add_argument("--output", required=True, type=pathlib.Path)
args = parser.parse_args()
if not args.confirm_disposable:
    parser.error("--confirm-disposable is required")
guest = Guest(args.vm)
results = []
for action in ["restart"] * 5 + ["force-reload"]:
    before = guest.execute("cat /run/testo-guest-additions.pid").strip()
    # The action exit code is checked before any later status query.
    guest.execute("set -e; /etc/init.d/testo-guest-additions " + action, timeout=15)
    end = time.monotonic() + 5
    while time.monotonic() < end:
        after = guest.execute("cat /run/testo-guest-additions.pid").strip()
        if before != after:
            break
        time.sleep(.05)
    assert before != after, (action, before, after)
    time.sleep(.2)
    with guest.channel() as sock:
        guest.send(sock, {"method": "check_avaliable", "version": "3.6.8"})
        reply = guest.receive(sock)
        assert reply.get("success") and reply.get("result") == {}, reply
    results.append({"action": action, "before": int(before), "after": int(after)})
    print("PASS", results[-1], flush=True)
args.output.parent.mkdir(parents=True, exist_ok=True)
args.output.write_text(json.dumps(results, indent=2) + "\n")
