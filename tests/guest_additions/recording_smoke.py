#!/usr/bin/env python3
"""Recording/exec regression gate. Use ONLY a disposable graphical Linux VM."""
import argparse
import base64
import hashlib
import json
import pathlib
import select
import shlex
import struct
import time
from vm_control import Guest

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--vm", required=True)
parser.add_argument("--uri", default="qemu:///session")
parser.add_argument("--confirm-disposable", action="store_true")
parser.add_argument("--input-fixture", required=True, type=pathlib.Path)
parser.add_argument("--output", required=True, type=pathlib.Path)
args = parser.parse_args()
if not args.confirm_disposable:
    parser.error("--confirm-disposable is required: this test sends guest input")
guest = Guest(args.vm, args.uri)
results = {}

def available(sock):
    guest.send(sock, {"method": "check_avaliable", "version": "3.6.8"})
    result = guest.receive(sock)
    assert result.get("success") and result.get("result") == {}, result
    return result

def reconnect_available():
    # libvirt's Unix listener can accept before the guest has reopened its
    # virtio port. Probe only read-only operations during this reset window.
    deadline = time.monotonic() + 8
    last_error = None
    while time.monotonic() < deadline:
        try:
            with guest.channel() as sock:
                sock.settimeout(1)
                available(sock)
                guest.send(sock, {"method": "get_tmp_dir", "version": "3.6.8"})
                reply = guest.receive(sock)
                assert reply.get("success") and reply.get("result", {}).get("path"), reply
                return
        except (OSError, EOFError) as error:
            last_error = error
            time.sleep(.15)
    raise AssertionError("Guest channel did not recover after recording") from last_error

def collect(sock, seconds, acknowledge=True, until=None):
    frames = []
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if not select.select([sock], [], [], max(0, end-time.monotonic()))[0]:
            break
        frame = guest.receive(sock)
        assert frame.get("success"), frame
        frames.append(frame)
        if frame.get("status") == "match":
            if acknowledge:
                guest.send(sock, {"status": "ready"})
            else:
                break
        if frame.get("status") == "finished" or (until and until(frame)):
            break
    return frames

def start(sock):
    available(sock)
    guest.send(sock, {"method": "record", "version": "3.6.8"})
    return collect(sock, 1)

def stop(sock):
    try:
        guest.input([guest.key("ctrl", True), guest.key("meta_l", True), guest.key("p", True)])
        frames = collect(sock, 6)
        assert frames and frames[-1].get("status") == "finished", frames
    finally:
        guest.input([guest.key("p", False), guest.key("meta_l", False), guest.key("ctrl", False)])
    available(sock)
    return frames

def relays():
    return int(guest.execute('grep -l "^testo-record-relay$" /sys/class/input/event*/device/name 2>/dev/null | wc -l').strip())

def released(timeout=3):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if not relays():
            return
        time.sleep(.1)
    raise AssertionError("Recording relays remained after the session")

def pointer_state():
    # Independent oracle: Xlib, not the GA's raw-X11 implementation.
    code = """import ctypes as c
x=c.CDLL('libX11.so.6')
x.XOpenDisplay.argtypes=[c.c_char_p]; x.XOpenDisplay.restype=c.c_void_p
x.XDefaultRootWindow.argtypes=[c.c_void_p]; x.XDefaultRootWindow.restype=c.c_ulong
x.XQueryPointer.argtypes=[c.c_void_p,c.c_ulong,c.POINTER(c.c_ulong),c.POINTER(c.c_ulong),c.POINTER(c.c_int),c.POINTER(c.c_int),c.POINTER(c.c_int),c.POINTER(c.c_int),c.POINTER(c.c_uint)]
d=x.XOpenDisplay(b':0'); assert d
root=c.c_ulong(); child=c.c_ulong(); rx=c.c_int(); ry=c.c_int(); wx=c.c_int(); wy=c.c_int(); mask=c.c_uint()
assert x.XQueryPointer(d,x.XDefaultRootWindow(d),c.byref(root),c.byref(child),c.byref(rx),c.byref(ry),c.byref(wx),c.byref(wy),c.byref(mask))
print(rx.value,ry.value,mask.value)
"""
    command = "env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 python3 -c " + shlex.quote(code)
    return tuple(map(int, guest.execute(command).split()))

def pointer_position():
    return pointer_state()[:2]

def click_barrier():
    with guest.channel() as sock:
        start(sock)
        for down in (True, False):
            guest.input([guest.button("left", down)])
            frames = collect(sock, 2, acknowledge=False)
            assert frames and frames[-1]["status"] == "match", frames
            # The desktop must still see the state from before this event.
            assert bool(pointer_state()[2] & 256) != down
            guest.send(sock, {"status": "ready"})
            frames = collect(sock, 6, until=lambda f: f.get("code") == 272 and f.get("value") == int(down))
            time.sleep(.1)
            assert any(f.get("code") == 272 and f.get("value") == int(down) for f in frames), frames
            assert bool(pointer_state()[2] & 256) == down
        stop(sock)
    released()
    return True

def broken_ack(partial):
    with guest.channel() as sock:
        start(sock)
        guest.input([guest.button("left", True)])
        frames = collect(sock, 2, acknowledge=False)
        assert frames and frames[-1]["status"] == "match", frames
        sock.sendall(b"\x14\0\0\0{" if partial else b"\xff\xff\xff\xff")
        released(34 if partial else 3)
    guest.input([guest.button("left", False)])
    reconnect_available()
    return True

def basic():
    with guest.channel() as sock:
        frames = start(sock)
        for down in (True, False):
            guest.input([guest.key("a", down)])
            frames.extend(collect(sock, 6, until=lambda f: f.get("code") == 30 and f.get("value") == int(down)))
        guest.input([{"type": "abs", "data": {"axis": "x", "value": 17000}},
                     {"type": "abs", "data": {"axis": "y", "value": 15000}}])
        frames.extend(collect(sock, .3))
        for button in ("left", "right", "middle"):
            for down in (True, False):
                guest.input([guest.button(button, down)])
                code = {"left": 272, "right": 273, "middle": 274}[button]
                frames.extend(collect(sock, 6, until=lambda f: f.get("code") == code and f.get("value") == int(down)))
        for wheel in ("wheel-up", "wheel-down"):
            guest.input([guest.button(wheel, True), guest.button(wheel, False)])
            frames.extend(collect(sock, 6, until=lambda f: f.get("code") == 8))
        matches = [f for f in frames if f.get("status") == "match"]
        assert len(matches) == 2, frames
        point = pointer_position()
        assert (matches[-1]["x"], matches[-1]["y"]) == point, (matches, point)
        pending = [(f["type"],f["code"],f["value"]) for f in frames if f.get("status") == "pending"]
        for event in [(0,30,1),(0,30,0),(1,272,1),(1,272,0),(1,273,1),(1,273,0),(1,274,1),(1,274,0),(1,8,1),(1,8,-1)]:
            assert event in pending, (event,pending)
        assert len([f for f in frames if f.get("status") == "move"]) == 4
        frames.extend(stop(sock))
        # Second recording must not contain events left over from the first.
        assert not start(sock)
        stop(sock)
    released()
    return {"pointer_oracle": point, "frames": frames, "repeated_session": True}

def disconnect(acknowledgement=False):
    with guest.channel() as sock:
        start(sock)
        assert relays() > 0
        if acknowledgement:
            guest.input([guest.button("left", True)])
            frames = collect(sock, 2, acknowledge=False)
            assert frames[-1]["status"] == "match", frames
            sock.sendall(b"\x10")  # Interrupted four-byte acknowledgement header.
    guest.input([guest.button("left", False)])
    released()
    if acknowledgement:
        reconnect_available()  # An interrupted frame requires a port reset.
    else:
        # Ordinary idle disconnection must not lose the first fresh request.
        with guest.channel() as sock:
            available(sock)
    return True

def acknowledgement_timeout():
    with guest.channel() as sock:
        sock.settimeout(35)
        start(sock)
        guest.input([guest.button("left", True)])
        frames = collect(sock, 2, acknowledge=False)
        assert frames[-1]["status"] == "match", frames
        begin = time.monotonic()
        error = guest.receive(sock)
        assert not error["success"], error
        assert b"timed out" in base64.b64decode(error["error"]), error
        assert time.monotonic()-begin < 33
        guest.input([guest.button("left", False)])
        available(sock)
    released()
    return True

def hotplug(mode):
    with guest.channel() as sock:
        start(sock)
        pid = guest.qga("guest-exec", path="/tmp/ga-input-fixture", arg=[mode], **{"capture-output": True})["pid"]
        frames = collect(sock, 8)
        status = guest.qga("guest-exec-status", pid=pid)
        assert status.get("exited") and status.get("exitcode") == 0, status
        pending = [(f["type"],f["code"],f["value"]) for f in frames if f.get("status") == "pending"]
        expected = [(0,46,1),(0,46,2),(0,46,0)] if mode == "keyboard" else [(1,273,1),(1,273,0),(1,8,-1)]
        for event in expected:
            assert event in pending, (event,pending)
        stop(sock)
    released()
    return frames

def execution_and_transfer():
    with guest.channel() as sock:
        available(sock)
        command = "for i in 0 1 2 3 4 5 6 7; do /usr/sbin/testo-guest-additions-cli set v$i value$i & done; wait; /usr/sbin/testo-guest-additions-cli get v7"
        guest.send(sock, {"method":"execute","version":"3.6.8","args":[command],"vars":{}})
        output = b""
        while True:
            frame = guest.receive(sock)
            assert frame["success"], frame
            result = frame["result"]
            if "stdout" in result:
                output += base64.b64decode(result["stdout"])[:-1]
            if result["status"] == "finished":
                break
        assert result["exit_code"] == 0 and len(result["vars"]) == 8, result
        assert b"value7" in output, output
        payload = bytes(range(256))*4096
        path = "/tmp/ga-record-transfer.bin"
        guest.send(sock, {"method":"copy_file","version":"3.6.8","args":[{"path":path,"content":None}]})
        sock.sendall(struct.pack("<Q", len(payload)) + payload)
        assert guest.receive(sock)["success"]
        guest.send(sock, {"method":"get_file_info","version":"3.6.8","args":{"path":path}})
        assert guest.receive(sock)["result"]["size"] == len(payload)
        guest.send(sock, {"method":"copy_files_out","version":"3.6.8","args":[path,"/tmp/ga-host-transfer.bin"]})
        assert guest.receive(sock)["success"]
        def raw(count):
            data = bytearray()
            while len(data)<count:
                piece = sock.recv(count-len(data))
                if not piece: raise EOFError()
                data.extend(piece)
            return data
        length, = struct.unpack("<Q", raw(8))
        assert length == len(payload)
        assert raw(length) == payload
        available(sock)
    return {"variables":8,"transfer_sha256":hashlib.sha256(payload).hexdigest()}

try:
    guest.upload(str(args.input_fixture), "/tmp/ga-input-fixture")
    guest.execute("chmod 755 /tmp/ga-input-fixture")
    for name, fn in [("basic", basic), ("click_barrier", click_barrier),
                     ("oversized_ack", lambda: broken_ack(False)),
                     ("partial_ack_timeout", lambda: broken_ack(True)),
                     ("disconnect_idle", disconnect),
                     ("rapid_reconnects", lambda: [disconnect() for _ in range(8)]),
                     ("disconnect_partial_ack", lambda: disconnect(True)),
                     ("ack_timeout", acknowledgement_timeout),
                     ("hotplug_keyboard_repeat", lambda: hotplug("keyboard")),
                     ("hotplug_relative_pointer", lambda: hotplug("pointer")),
                     ("exec_and_transfer", execution_and_transfer)]:
        print("RUN", name, flush=True)
        results[name] = fn()
        print("PASS", name, flush=True)
finally:
    try:
        guest.input([guest.key(k, False) for k in ("a", "c", "p", "meta_l", "ctrl")] +
                    [guest.button(b, False) for b in ("left", "right", "middle")])
    except Exception as error:
        print("Input cleanup failed:", error, flush=True)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(results, indent=2)+"\n")
