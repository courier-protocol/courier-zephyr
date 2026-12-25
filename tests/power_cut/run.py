#!/usr/bin/env python3
"""Loss of power at the level of the process, for the complete stack without a radio.

Part 1: a new device loses its power at every 16-byte line of its first life.
Part 2: chains of 30 lives with a cut at a random byte, always with the same flash file.

After each restart the script checks: the stack starts; the credential, the binding and the
records that the device confirmed exist; the EID counter is above every value that the device
used before; the queue holds the confirmed messages that did not expire.

A cut inside of a 16-byte line can leave an entry of the allocation table that passes the 8-bit
check of NVS. Part 2 includes such cuts.

Usage: run.py <zephyr.exe> [seed]
"""
import concurrent.futures
import os
import random
import subprocess
import sys
import tempfile

EXE = sys.argv[1]
SEED = int(sys.argv[2]) if len(sys.argv) > 2 else 1


class Device:
    def __init__(self, folder):
        self.folder = folder
        self.credential = None
        self.bound = False
        self.counter = -1
        self.stored = 0
        self.sent = []

    def life(self, cut):
        """Runs until the cut. Returns the number of bytes written, or None after a cut."""
        out = subprocess.run(
            [EXE, f"-flash={self.folder}/flash.bin", "-testargs", str(cut)],
            capture_output=True, text=True, timeout=60, cwd=self.folder).stdout
        lines = [x.split() for x in out.splitlines() if x]
        start = True
        sent = 0
        writing = None
        for w in lines:
            match w:
                case ["fail", *_]:
                    raise AssertionError(f"cut {cut}: {' '.join(w)}")
                case ["boot", "identity", identity, "bindings", bindings]:
                    assert identity == "1" or self.credential is None, "identity lost"
                    assert bindings == "1" or not self.bound, "binding lost"
                case ["credential", value]:
                    assert self.credential in (None, value), "another identity"
                    self.credential = value
                case ["bound"]:
                    self.bound = True
                case ["data", value]:
                    # The last confirmed value, or the value whose write the cut interrupted.
                    assert int(value) in (self.stored, self.stored + 1), (value, self.stored)
                    self.stored = int(value)
                case ["stored", value]:
                    self.stored = int(value)
                case ["sent", _]:
                    sent += 1
                case ["counter", value]:
                    if start:
                        assert int(value) > self.counter, f"EID counter {value} used before"
                        start = False
                        # The messages of this life went out just before.
                        self.sent += [int(value)] * sent
                    assert int(value) >= self.counter
                    self.counter = int(value)
                case ["free", value]:
                    # A message expires after 72 h of operation: 288 values of the counter. A
                    # restart skips up to 16 values, which count as time. A message whose
                    # confirmation the cut suppressed can also be in the queue.
                    alive = sum(self.counter - c < 288 - 1 for c in self.sent)
                    assert int(value) <= 8 - alive, (value, self.counter, self.sent)
                case ["written", value]:
                    writing = int(value)
        if writing is None:
            assert ["cut"] in lines, f"cut {cut}: no regular end:\n{out[-600:]}"
        return writing


def first_life(cut):
    with tempfile.TemporaryDirectory(prefix="courier-cut-") as folder:
        d = Device(folder)
        d.life(cut)
        d.life(0)


def chain(seed, total):
    r = random.Random(seed)
    with tempfile.TemporaryDirectory(prefix="courier-cut-") as folder:
        d = Device(folder)
        for _ in range(30):
            d.life(r.randrange(1, total))
        d.life(0)
        return d.counter


def main():
    with tempfile.TemporaryDirectory(prefix="courier-cut-") as folder:
        total = Device(folder).life(0)
    print(f"{total} bytes in the first life")
    failures = 0
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() // 2 or 1) as pool:
        jobs = {pool.submit(first_life, c): f"cut {c}" for c in range(1, total + 16, 16)}
        jobs |= {pool.submit(chain, SEED * 1000 + i, total): f"chain {i}" for i in range(40)}
        for job in concurrent.futures.as_completed(jobs):
            if job.exception():
                failures += 1
                print(f"FAIL {jobs[job]}: {job.exception()}")
    print(f"{len(jobs) - 40} cuts of the first life, 40 chains of 30 cuts, {failures} failures")
    return failures != 0


if __name__ == "__main__":
    sys.exit(main())
