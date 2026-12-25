#!/usr/bin/env python3
"""Runs the stack measurement in QEMU (mps2-an521, Cortex-M33) against the test peer.

Steps: start, identity, binding, handshake, uplink, command, offer of a firmware (signature
check), transfer with decryption and digest check. The script prints the
high-water mark of every thread after each step.

Usage: run.py <zephyr.elf> <peer>
Exit code 0 if every step ran.
"""
import queue
import subprocess
import sys
import threading
import time

SERVER_NAME = "iot.example.com"


class Process:
    def __init__(self, name, args, inbox):
        self.name = name
        self.process = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT, text=True, errors="replace")
        threading.Thread(target=self.pump, args=(inbox,), daemon=True).start()

    def pump(self, inbox):
        for line in self.process.stdout:
            inbox.put((self.name, line.strip()))
        inbox.put((self.name, "@@end"))

    def send(self, line):
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()


def main(elf, peer_exe):
    inbox = queue.Queue()
    peer = Process("peer", [peer_exe, SERVER_NAME], inbox)
    qemu = Process("device", ["qemu-system-arm", "-machine", "mps2-an521", "-nographic",
                              "-serial", "mon:stdio", "-kernel", elf], inbox)
    address, advertisement, connected, last_adv = 1, None, False, 0.0
    cred_r = cred_i = author = None
    stacks, seen, sent, step = {}, [], set(), "ready"
    end = time.monotonic() + 280

    def once(key, *lines):
        if key not in sent:
            sent.add(key)
            for target, line in lines:
                target.send(line)

    try:
        while time.monotonic() < end:
            now = time.monotonic()
            if advertisement and not connected and now - last_adv > 0.3:
                last_adv = now
                peer.send(f"adv {address:012x} {advertisement[0]} {advertisement[1]}")
            try:
                source, line = inbox.get(timeout=0.1)
            except queue.Empty:
                continue
            word, _, rest = line.partition(" ")
            if word == "@@end":
                print(f"{source} ended")
                return 1
            if source == "peer":
                if word == "cred_r":
                    cred_r = rest
                elif word == "author":
                    author = rest
                elif word == "connect":
                    connected = True
                    qemu.send("connect")
                    peer.send("connected 247")
                elif word == "write":
                    qemu.send(f"frame {rest}")
                    peer.send("written")
                elif word == "disconnect":
                    connected = False
                    qemu.send("disconnected")
                    peer.send("disconnected")
                else:
                    print(f"peer: {line}")
                    seen.append(line)
                    if word == "context":
                        once("context", (qemu, "measure handshake"), (qemu, "send"))
                    elif word == "uplink":
                        once("uplink", (qemu, "measure uplink"), (peer, "request 1 value "),
                             (peer, "request 2 action 1"))
                    elif line.startswith("fw-status 5 1"):
                        once("offer", (qemu, "measure offer"))
                    elif sum(x.startswith("response") for x in seen) == 2:
                        once("command", (qemu, "measure command"), (peer, "offer 5 9000"))
            elif word in ("@adv0", "@adv1"):
                advertisement = (word[4], rest)
            elif word == "@silent":
                advertisement = None
            elif word == "@rotate":
                address += 1
            elif word == "@notify":
                peer.send(f"frame {rest}")
            elif word == "@disconnect":
                connected = False
                qemu.send("disconnected")
                peer.send("disconnected")
            elif word == "@stack":
                at, thread, used, _, size = rest.split()
                stacks.setdefault(thread, {})[at] = int(used)
                if thread == "courier" and at == "image":
                    end = min(end, time.monotonic() + 1)
                    step = "done"
            elif word == "@credential":
                cred_i = rest
            elif word == "@ready":
                peer.send(f"device {cred_i}")
                qemu.send(f"bind {SERVER_NAME} {cred_r}")
                qemu.send("measure bind")
                qemu.send(f"trust {author}")
            else:
                print(f"device: {line}")
                if line.endswith("image 5: trial boot"):
                    # The image is complete and checked. The device resets after 3 s.
                    once("image", (qemu, "measure image"))
    finally:
        for p in (peer, qemu):
            p.process.kill()
    steps = ["start", "identity", "bind", "handshake", "uplink", "command", "offer", "image"]
    print("stack use in bytes, high-water mark after each step")
    print(f"{'thread':12}" + "".join(f"{s:>11}" for s in steps))
    for thread, values in stacks.items():
        print(f"{thread:12}" + "".join(f"{values.get(s, '-'):>11}" for s in steps))
    return 0 if step == "done" else 1


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.exit(main(*sys.argv[1:]))
