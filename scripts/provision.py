#!/usr/bin/env python3
"""Gives a device its identity and its server, over the serial port of the shell.

    scripts/provision.py --port /dev/ttyACM0 --subject sensor-1 \\
        --server iot.example.com --server-credential <hex or file>

1. The device creates its key pair ("courier provision"). The private key stays in the device.
   This tool never sees it. An identity that exists is not replaced.
2. The tool writes the public credential of the device to <out>.cred and <out>.json and prints
   the registration line. The operator of the server enters it, in the demo server as
   "/device <line>".
3. With --server the device stores the name and the public credential of its server
   ("courier bind").

--port takes a serial port or the pseudo terminal that native_sim prints. Needs pyserial.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("pyserial is missing: pip install pyserial")

ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")
LINE = re.compile(r"courier-registration:1:([0-9a-f]+)\r?\n")
SUBJECT = re.compile(r"[!-~]+")


class Shell:
    def __init__(self, port, baud, timeout):
        self.port = serial.Serial(port, baud, timeout=0.1)
        self.timeout = timeout
        # Ends a line that somebody typed before.
        self.port.write(b"\x03\r\n")
        time.sleep(0.3)
        self.port.reset_input_buffer()

    def command(self, text, *patterns):
        """Sends a command and returns the match of the first pattern in the output."""
        # Small blocks: the shell reads the port in a thread of low priority.
        data = (text + "\r\n").encode()
        for i in range(0, len(data), 16):
            self.port.write(data[i:i + 16])
            self.port.flush()
            time.sleep(0.005)
        output, end = "", time.monotonic() + self.timeout
        while time.monotonic() < end:
            output += self.port.read(self.port.in_waiting or 1).decode(errors="replace")
            clean = ANSI.sub("", output)
            for p in patterns:
                m = re.search(p, clean)
                if m:
                    return m
        name = " ".join(text.split()[:2])
        sys.exit(f"no answer to \"{name}\" within {self.timeout} s. Is this the port of the "
                 "Zephyr shell, and is no other program connected to it?")


def server_credential(value):
    """Hex digits, or a file with the bytes or the hex digits of the credential."""
    if os.path.exists(value):
        with open(value, "rb") as f:
            data = f.read()
        try:
            data = bytes.fromhex(data.decode().strip())
        except ValueError:
            pass
    else:
        try:
            data = bytes.fromhex(value)
        except ValueError:
            sys.exit("--server-credential is no file and no hex string")
    if not 0 < len(data) <= 190:
        sys.exit("the credential of the server must have 1 to 190 bytes")
    return data.hex()


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port", required=True)
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--subject", required=True, help="name of the device, no spaces")
    p.add_argument("--server", help="name of the server")
    p.add_argument("--server-credential", action="append",
                   help="public credential of the server, hex or file, never a private key. Give it "
                        "a second time for the public credential of the reserve key")
    p.add_argument("--out", help="prefix of the output files, default: the subject")
    p.add_argument("--timeout", type=float, default=20)
    o = p.parse_args()
    if bool(o.server) != bool(o.server_credential):
        p.error("--server and --server-credential belong together")
    for name in (o.subject, o.server or "x"):
        if not SUBJECT.fullmatch(name) or any(c in name for c in "\"'\\"):
            p.error(f"invalid name: {name}")
    creds = [server_credential(c) for c in o.server_credential or []]
    if len(creds) > 2 or len(set(creds)) != len(creds):
        p.error("--server-credential: at most two different credentials")
    cred_r = " ".join(creds)

    shell = Shell(o.port, o.baud, o.timeout)
    m = shell.command(f"courier provision {o.subject}", LINE, r"provision: (-?\d+)",
                      r"no identity \((-?\d+)\)", r"courier: (command not found)")
    if m.re is not LINE:
        sys.exit(f"the device refused the identity: {m.group(1)}")
    line = "courier-registration:1:" + m.group(1)
    tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), "registration.py")
    out = o.out or o.subject
    r = subprocess.run([sys.executable, tool, out], input=line, text=True, capture_output=True)
    if r.returncode != 0:
        sys.exit(r.stderr.strip())
    with open(out + ".json") as f:
        subject = json.load(f)["subject"]
    if subject != o.subject:
        print(f"The device has an identity already: {subject}. It was not replaced.")
    print(r.stdout.strip())
    print(f"Files: {out}.cred, {out}.json (public data)")

    if o.server:
        m = shell.command(f"courier bind {o.server} {cred_r}", r"binding \d+ to ",
                          r"bind: (-?\d+)", r"(cred_r is no hex)",
                          r"(wrong parameter count)")
        if m.group(0) == "wrong parameter count" and len(creds) == 2:
            sys.exit("the firmware does not know the reserve key of the server. Build it again with "
                     "this version of the module")
        if m.lastindex:
            sys.exit(f"the device refused the server: {m.group(1)}")
        print(f"The device has the server {o.server}.")
    print("Register the device at the server. Demo server: enter")
    print(f"/device {line}")


if __name__ == "__main__":
    main()
