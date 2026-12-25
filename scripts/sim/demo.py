#!/usr/bin/env python3
"""Runs one sample on native_sim with server, gateway and radio, for a try without hardware.
scripts/demo.sh starts it. Lines from stdin go to the server, for example "/get interval". A line
with a leading "!" goes to the console of the device, for example "!courier status"."""
import argparse
import asyncio
import sys

from harness import System


async def main(o):
    s = System(o, o.sample)
    try:
        await s.start_network()
        await s.provision("demo-1")
        print("\nThe device has its key and its server. A gateway connects once per minute.\n"
              "Lines that you type go to the server. A line with a leading \"!\" goes to the "
              "console of the device.\nCtrl-C ends the demo.\n", flush=True)
        loop, reader = asyncio.get_running_loop(), asyncio.StreamReader()
        await loop.connect_read_pipe(lambda: asyncio.StreamReaderProtocol(reader), sys.stdin)
        while True:
            line = await reader.readline()
            if not line:
                # No terminal: run until somebody ends the program.
                await asyncio.sleep(o.seconds or 1e9)
                return
            if line.startswith(b"!"):
                s.device.send(line[1:].decode().strip())
            elif line.strip():
                s.server.send(line.decode().strip())
    finally:
        await s.stop()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--build", required=True)
    p.add_argument("--port", type=int, default=9300)
    p.add_argument("--work")
    p.add_argument("--seconds", type=float, default=0, help="end without a terminal")
    p.add_argument("sample", choices=["hello", "telemetry", "command"])
    try:
        asyncio.run(main(p.parse_args()))
    except KeyboardInterrupt:
        pass
