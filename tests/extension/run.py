#!/usr/bin/env python3
"""The interface for a library on top of Courier: hooks, and messages over a restart. Each life of
the device is a process with the same flash file. No gateway and no server.

Usage: run.py <zephyr.exe>
"""
import subprocess
import sys
import tempfile

EXE = sys.argv[1]
STOPPED, CONNECTING = 0, 2
EPERM = 1
TIMED_OUT = 1
HOUR = 3600


class Life:
    def __init__(self, flash, *steps):
        out = subprocess.run([EXE, f"-flash={flash}", "-testargs", *steps], capture_output=True,
                             timeout=60).stdout.decode(errors="replace")
        self.text = out
        self.lines = [x.split() for x in out.splitlines()]
        self.ended = ["end"] in self.lines

    def all(self, word):
        return [list(map(int, x[1:])) for x in self.lines if x[:1] == [word]]

    def step(self, name):
        return next(int(x[2]) for x in self.lines if x[:2] == ["step", name])


def test_hooks(flash):
    a = Life(flash, "start", "polls", "call", "sleep=60", "queued")
    assert a.ended, a.text
    assert a.step("start") == 0 and a.step("call") == 42 and a.step("queued") == 0, a.text
    # prepare runs before the stack, started after it.
    assert a.all("prepare") == [[STOPPED]], a.text
    assert len(a.all("started")) == 1 and a.all("started")[0][0] != STOPPED, a.text
    b = Life(flash, "start", "sleep=61", "polls")
    assert b.all("started") == [[CONNECTING]], b.text
    # The function asked for each 10 seconds. No other work wakes the thread that often.
    assert 6 <= b.step("polls") <= 8, b.text


def test_refused_start(flash):
    a = Life(flash, "refuse", "start", "queued")
    assert a.step("start") == -EPERM and not a.all("started"), a.text
    assert a.step("queued") < 0, "the stack runs"


def test_expired(flash):
    a = Life(flash, "start", "send=60", "queued", "sleep=120", "queued")
    assert a.step("send") == 0 and a.step("queued") == 1, a.text
    result = a.all("result")
    assert len(result) == 1 and result[0][0] == TIMED_OUT and result[0][2] == 1, a.text
    assert 60 <= result[0][1] <= 90, a.text
    assert a.lines[-2] == ["step", "queued", "0"], a.text


def test_restart(flash):
    """The callback of a message that an earlier life queued. The clock of the stack goes forward
    at a restart, so the lifetime is long."""
    a = Life(flash, "start", f"send={12 * HOUR}", "sleep=5", "queued")
    assert a.step("queued") == 1 and not a.all("result"), a.text
    b = Life(flash, "start", "queued", "watch", f"sleep={13 * HOUR}", "queued")
    assert b.step("queued") == 1 and b.step("watch") == 1, b.text
    result = b.all("result")
    assert len(result) == 1 and result[0][0] == TIMED_OUT and result[0][2] == 1, b.text
    c = Life(flash, "start", "watch", "queued", f"sleep={13 * HOUR}")
    assert c.step("watch") == 0 and c.step("queued") == 0 and not c.all("result"), c.text


def test_fatal(flash):
    """The function runs one time, with the reason of the kernel and the one of Courier."""
    K_OOPS, K_PANIC = 3, 4
    for way, expected in (("oops", [K_OOPS, 0]), ("panic", [K_PANIC, 1]), ("random", [K_PANIC, 2])):
        for steps in ((f"crash={way}",), ("start", f"crash={way}")):
            a = Life(flash, *steps)
            assert not a.ended and a.all("fatal") == [expected], (way, a.text)


failed = 0
for name, test in list(globals().items()):
    if name.startswith("test_"):
        with tempfile.TemporaryDirectory() as folder:
            try:
                test(f"{folder}/flash.bin")
                print(f"PASS {name}")
            except AssertionError as e:
                print(f"FAIL {name}: {e}")
                failed = 1
sys.exit(failed)
