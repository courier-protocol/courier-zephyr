#!/usr/bin/env python3
"""End-to-end tests of the samples without hardware. harness.py describes the simulation.

  hello      provisioning with scripts/provision.py over the pseudo terminal, key exchange,
             message with result, restart with the same keys
  telemetry  several values per message, gateway without network with later delivery
  command    requests of the server, invalid values, unknown path and method, stored setting

Usage: system.py --build DIR [--port N] [--work DIR] SCENARIO
DIR is COURIER_BUILD of scripts/build-sample.sh. Exit code 0 on success. Each scenario uses
10 TCP ports from N on. scripts/test-samples.sh builds everything and runs this program.
"""
import argparse
import asyncio
import json
import subprocess
import time

from harness import SESSION, System


async def hello(s):
    await s.start_network()
    await s.provision("hello-1")
    s.ok("scripts/provision.py created the identity and set the server")
    await s.server.expect("uplink from ", timeout=120)
    await s.server.expect("hello 0", timeout=5)
    await s.device.expect("hello 0: received by the server", timeout=SESSION)
    s.ok("the server has the message, the device has the answer")
    await s.server.expect("hello 1", timeout=2 * SESSION)
    await s.power_off()
    count = len(s.server.lines)
    await s.boot()
    await s.device.expect("client ready", timeout=10)
    await s.server.expect("hello 0", start=count, timeout=2 * SESSION)
    assert not any("keys changed" in x for x in s.server.lines)
    s.ok("after a restart the device continues with its keys")


async def telemetry(s):
    await s.start()
    await s.server.expect("/temp", timeout=5)
    await s.device.expect("values stored by the server", timeout=SESSION)
    s.ok("the server stored a message with 6 values")

    # The gateway loses its network address. It has the consent of the server in its cache.
    route = json.loads(s.tool("ip", "-j", "route", "show", "default"))[0]
    address = next(a for i in json.loads(s.tool("ip", "-j", "addr", "show", route["dev"]))
                   for a in i["addr_info"] if a["family"] == "inet")
    cidr = f"{address['local']}/{address['prefixlen']}"
    s.tool("ip", "addr", "del", cidr, "dev", route["dev"])
    try:
        await s.gateway.expect("offline", timeout=20)
        await asyncio.sleep(1)
        connections, uplinks = s.radio.connections, sum("uplink from" in x for x in s.server.lines)
        end = time.monotonic() + 2 * SESSION
        while s.radio.connections == connections or s.radio.links:
            assert time.monotonic() < end, "no session with the offline gateway"
            await asyncio.sleep(0.2)
        assert sum("uplink from" in x for x in s.server.lines) == uplinks
        s.ok("the gateway without network took messages from the device")
        # The device is off from here. What arrives now was in the gateway.
        await s.power_off()
    finally:
        s.tool("ip", "addr", "add", cidr, "dev", route["dev"])
        s.tool("ip", "route", "replace", "default", "via", route["gateway"])
    count = len(s.server.lines)
    await s.gateway.expect("online", start=len(s.gateway.lines) - 1, timeout=20)
    await s.server.expect("uplink from ", start=count, timeout=60)
    s.ok("the gateway delivered them later, while the device was off")


async def command(s):
    await s.start_network()
    await s.provision("command-1")
    await s.device.expect("client ready", timeout=120)
    await s.server.expect("/interval: 900", timeout=120)
    s.ok("the server has the first message of the device")
    for line in ("/put interval 60", "/put interval 5", "/post identify 2", "/get nothing"):
        s.server.send(line)
    for answer in ("response 2.04", "response 4.00", "response 4.04"):
        await s.server.expect(answer, timeout=2 * SESSION)
    # The server keeps 4 open requests per device.
    s.server.send("/get identify")
    await s.server.expect("response 4.05", timeout=2 * SESSION)
    await s.device.expect("led off")
    assert s.device.times("interval 60 s") == 1 and s.device.times("identify for 2 s") == 1
    s.ok("setting stored, command executed once, 4.00 for a wrong value, 4.04 for an unknown "
         "path, 4.05 for an unknown method")
    await s.power_off()
    count = len(s.server.lines)
    await s.boot()
    await s.device.expect("interval 60 s")
    s.server.send("/get interval")
    await s.server.expect("response 2.05 60", start=count, timeout=2 * SESSION)
    s.ok("the setting survives a restart")


async def main(o):
    address = "127.0.0.1"
    if o.scenario == "telemetry":
        # This scenario takes the address of the container away, for the offline part.
        own = subprocess.run(["hostname", "-I"], check=True, capture_output=True, text=True)
        address = own.stdout.split()[0]
    s = System(o, o.scenario, address)
    try:
        await SCENARIOS[o.scenario](s)
        print(f"PASS {o.scenario}: {time.monotonic() - s.t0:.0f} s")
    finally:
        await s.stop()


# Each scenario uses the sample of the same name.
SCENARIOS = {f.__name__: f for f in (hello, telemetry, command)}

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--build", required=True)
    p.add_argument("--port", type=int, default=9100)
    p.add_argument("--work")
    p.add_argument("scenario", choices=SCENARIOS)
    asyncio.run(main(p.parse_args()))
