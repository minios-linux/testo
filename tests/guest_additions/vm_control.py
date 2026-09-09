"""QEMU control helpers for explicitly selected, disposable integration guests."""
import base64
import json
import socket
import struct
import subprocess
import time
import xml.etree.ElementTree as ET

class Guest:
    def __init__(self, vm, uri="qemu:///session"):
        self.vm, self.uri = vm, uri

    def virsh(self, *args):
        return subprocess.check_output(["virsh", "-c", self.uri, *args], text=True, timeout=15)

    def qga(self, command, **arguments):
        request = {"execute": command}
        if arguments:
            request["arguments"] = arguments
        reply = json.loads(self.virsh("qemu-agent-command", self.vm, json.dumps(request)))
        if "error" in reply:
            raise RuntimeError(reply["error"])
        return reply["return"]

    def execute(self, command, timeout=30):
        pid = self.qga("guest-exec", path="/bin/sh", arg=["-c", command], **{"capture-output": True})["pid"]
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            result = self.qga("guest-exec-status", pid=pid)
            if result.get("exited"):
                out = base64.b64decode(result.get("out-data", "")).decode(errors="replace")
                err = base64.b64decode(result.get("err-data", "")).decode(errors="replace")
                if result.get("exitcode", 1):
                    raise RuntimeError((command, result, out, err))
                return out + err
            time.sleep(.05)
        raise TimeoutError(command)

    def upload(self, local, remote):
        handle = self.qga("guest-file-open", path=remote, mode="wb")
        try:
            with open(local, "rb") as source:
                while True:
                    data = source.read(32768)
                    if not data:
                        break
                    count = self.qga("guest-file-write", handle=handle, **{"buf-b64": base64.b64encode(data).decode()})["count"]
                    if count != len(data):
                        raise IOError("short guest write")
        finally:
            self.qga("guest-file-close", handle=handle)

    def channel(self):
        xml = ET.fromstring(self.virsh("dumpxml", self.vm))
        path = next(x.find("source").get("path") for x in xml.findall("devices/channel")
                    if x.find("target").get("name") == "negotiator.0")
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(7)
        try:
            sock.connect(path)
        except BaseException:
            sock.close()
            raise
        return sock

    def input(self, events):
        return self.virsh("qemu-monitor-command", self.vm,
                          json.dumps({"execute": "input-send-event", "arguments": {"events": events}}))

    @staticmethod
    def key(name, down):
        return {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": name}}}

    @staticmethod
    def button(name, down):
        return {"type": "btn", "data": {"down": down, "button": name}}

    @staticmethod
    def send(sock, frame):
        data = json.dumps(frame).encode()
        sock.sendall(struct.pack("<I", len(data)) + data)

    @staticmethod
    def receive(sock):
        def exact(count):
            result = bytearray()
            while len(result) < count:
                data = sock.recv(count - len(result))
                if not data:
                    raise EOFError("guest channel disconnected")
                result.extend(data)
            return result
        size, = struct.unpack("<I", exact(4))
        if not 0 < size <= 1048576:
            raise ValueError("invalid frame length")
        return json.loads(exact(size))
