"""Simulation without hardware: device samples on native_sim, the programs `courier-gateway` and
`courier-server` of the courier repository with HTTPS between them, and MCUboot.

Two virtual Bluetooth controllers (Bumble) share one virtual link. The device uses the first one
over HCI. The second one is the radio of the gateway: the gateway connects to it with its option
--radio-bridge. Keys are created for each run.

A reset of the device ends its process. The tests then run MCUboot (native_sim) on the flash file
and start the device again.
"""
import asyncio
import os
import re
import secrets
import subprocess
import sys
import tempfile
import time

from bumble.controller import Controller
from bumble.core import UUID
from bumble.device import Device, Peer
from bumble.hci import Address, HCI_Error
from bumble.link import LocalLink
from bumble.transport import open_transport

PROFILE_L = UUID("c616955a-b6d2-418a-b730-52c9e8818982")
TRANSFER = UUID("6618bec3-cc2b-4b70-a36a-a9809677fdec")
SERVER_NAME = "iot.example.com"
MCUBOOT_DIR = os.environ.get("MCUBOOT") or os.environ["ZEPHYR_BASE"] + "/../bootloader/mcuboot"
IMGTOOL = os.environ.get("IMGTOOL", MCUBOOT_DIR + "/scripts/imgtool.py")
PROVISION = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "provision.py")
# Values of samples/fw_update/prj.conf.
VENDOR = "0e4c8a7ab1d24f0d9f3de9c1a5b76210"
CLASS = "5d1f3b2c6a7848e2a0b94c1d8e7f6031"
# Partitions of native_sim.
SLOT0, SLOT1, SLOT_SIZE, SECTOR = 0xC000, 0x75000, 0x69000, 0x1000
# The gateway connects to a device once per minute (spec.md, Section 4.6).
SESSION = 100


# Colours and cursor movements of the shell, and its prompt.
TERMINAL = re.compile(r"\x1b\[[0-9;]*[A-Za-z]|uart:~\$ ")


class Lines:
    """A process with a line interface on stdin and stdout."""

    def __init__(self, name, show):
        self.name, self.show, self.lines, self.on_line = name, show, [], None

    async def start(self, *args):
        self.process = await asyncio.create_subprocess_exec(
            *args, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.STDOUT)
        self.task = asyncio.create_task(self.pump())

    async def pump(self):
        while line := await self.process.stdout.readline():
            text = TERMINAL.sub("", line.decode(errors="replace")).rstrip()
            # The shell repeats a log line when it draws the prompt again.
            if not text or (text[0] == "[" and self.lines[-1:] == [text]):
                continue
            if self.on_line and self.on_line(text):
                continue
            self.lines.append(text)
            if self.show:
                print(f"  {self.name}| {text}", flush=True)

    def send(self, text):
        self.process.stdin.write(text.encode() + b"\n")

    async def expect(self, part, start=0, timeout=90):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            for line in self.lines[start:]:
                if part in line:
                    return line
            await asyncio.sleep(0.02)
        raise TimeoutError(f"{self.name}: no '{part}' within {timeout} s")

    async def count(self, part, number, timeout=90):
        end = time.monotonic() + timeout
        while sum(part in line for line in self.lines) < number:
            if time.monotonic() > end:
                raise TimeoutError(f"{self.name}: not {number} times '{part}'")
            await asyncio.sleep(0.02)

    def times(self, part):
        return sum(part in x for x in self.lines)

    async def stop(self):
        if self.process.returncode is None:
            self.process.kill()
        await self.process.wait()
        self.task.cancel()


class BridgeRadio:
    """The Bluetooth central of the gateway, controlled over TCP."""

    def __init__(self, central, controller):
        self.controller = controller
        self.central, self.links, self.addresses, self.out = central, {}, {}, None
        self.connections, self.t0 = 0, time.monotonic()
        # Number of frames with a part of a blob that the radio changes.
        self.damage = 0
        self.damaged = 0
        central.on("advertisement", self.advertisement)

    async def listen(self, port):
        self.server = await asyncio.start_server(self.serve, "127.0.0.1", port)

    def log(self, text):
        print(f"  radio| {time.monotonic() - self.t0:6.1f} {text}", flush=True)

    def send(self, line):
        if line.startswith(("conn", "disc")):
            self.log(line)
        if self.out:
            self.out.write(line.encode() + b"\n")

    def advertisement(self, adv):
        address = bytes(adv.address)[:6].hex()
        self.addresses[address] = adv.address
        if adv.is_connectable:
            self.send(f"adv {address} {bytes(adv.data).hex()}")

    async def scan(self):
        for _ in range(20):
            try:
                await self.central.start_scanning(active=False, filter_duplicates=False)
                return
            except (AssertionError, HCI_Error) as e:
                # The virtual controller still ends the last operation.
                self.log(f"scan: {e!r}")
                await asyncio.sleep(0.2)

    async def serve(self, reader, writer):
        self.out = writer
        await self.scan()
        while line := await reader.readline():
            word, *rest = line.decode().split()
            if word != "write":
                self.log(line.decode().strip())
            if word == "connect":
                queue = self.links[rest[1]] = asyncio.Queue()
                asyncio.create_task(self.link(rest[0], rest[1], queue))
            elif rest[0] in self.links:
                self.links[rest[0]].put_nowait(
                    bytes.fromhex(rest[1]) if word == "write" else None)
        self.out = None

    async def link(self, address, conn, queue):
        connection = None
        try:
            await self.central.stop_scanning()
            connection = await asyncio.wait_for(self.central.connect(self.addresses[address]), 10)
            closed = asyncio.Event()

            def on_closed(_reason):
                closed.set()
                queue.put_nowait(None)

            connection.on("disconnection", on_closed)
            peer = Peer(connection)
            mtu = await peer.request_mtu(247)
            service = (await peer.discover_services([PROFILE_L]))[0]
            transfer = (await service.discover_characteristics([TRANSFER]))[0]
            await transfer.discover_descriptors()
            ready = asyncio.Event()

            def frame(value):
                # The device can send its first frame before `subscribe` returns.
                if not ready.is_set():
                    ready.set()
                    self.send(f"connected {conn} {mtu}")
                self.send(f"frame {conn} {bytes(value).hex()}")

            await transfer.subscribe(frame)
            if not ready.is_set():
                ready.set()
                self.send(f"connected {conn} {mtu}")
            self.connections += 1
        except Exception as e:  # noqa: BLE001, every failure is a failed connection
            self.log(f"connect failed: {e!r}")
            # The virtual controller does not execute the command that cancels a connection. After
            # a change of the device address it would refuse every later connection.
            self.controller.pending_le_connection = None
            if connection:
                try:
                    await asyncio.wait_for(connection.disconnect(), 5)
                except Exception:  # noqa: BLE001
                    pass
            self.links.pop(conn, None)
            self.send(f"connect-failed {address}")
            await self.scan()
            return
        try:
            while (data := await queue.get()) is not None:
                if self.damage and data[0] >> 6 == 2 and len(data) > 200:
                    data = data[:100] + bytes([data[100] ^ 1]) + data[101:]
                    self.damage -= 1
                    self.damaged += 1
                await transfer.write_value(data, with_response=False)
                if queue.empty():
                    self.send(f"written {conn}")
        except Exception as e:  # noqa: BLE001
            self.log(repr(e))
        if not closed.is_set():
            try:
                await connection.disconnect()
            except Exception as e:  # noqa: BLE001
                self.log(repr(e))
        self.links.pop(conn, None)
        self.send(f"disconnected {conn}")
        await self.scan()


class Link(LocalLink):
    """Bumble names the random address of a controller as the sender. Linux connects with the
    public address."""

    def send_acl_data(self, sender_controller, destination_address, transport, data):
        connection = sender_controller.le_connections.get(destination_address)
        receiver = self.find_le_controller(destination_address)
        if connection is None or receiver is None:
            return
        asyncio.get_running_loop().call_soon(
            lambda: receiver.on_link_acl_data(connection.self_address, transport, data))


class PacedSink:
    """Passes packets to the device with the rate of a fast Bluetooth link. The virtual link has
    no flow control, and native_sim drops packets when its buffers are full. A real link layer
    repeats a packet until the device has a buffer for it."""

    def __init__(self, sink):
        self.sink, self.queue = sink, asyncio.Queue()
        self.task = asyncio.create_task(self.run())

    def on_packet(self, packet):
        self.queue.put_nowait(packet)

    async def run(self):
        while True:
            packet = await self.queue.get()
            self.sink.on_packet(packet)
            if packet[0] == 2:
                await asyncio.sleep(0.0015)


class System:
    def __init__(self, options, sample, address="127.0.0.1", name=None):
        self.o, self.address, self.port = options, address, options.port
        self.sim = f"{options.build}/{sample}-native_sim/zephyr/zephyr.exe"
        # First log line of the sample after the start of the client.
        self.marker = f"Courier {sample.replace('fw_', 'firmware ')} sample"
        self.dir = tempfile.mkdtemp(prefix=f"courier-{name or sample}-", dir=options.work)
        self.flash = f"{self.dir}/flash.bin"
        self.boots = 0
        self.device = self.controller = self.transport = self.gateway = self.server = None
        self.t0 = time.monotonic()

    def ok(self, text):
        print(f"ok {time.monotonic() - self.t0:6.1f} s: {text}", flush=True)

    def tool(self, *args):
        return subprocess.run(args, check=True, capture_output=True, text=True).stdout

    def bin(self, name):
        return os.path.join(self.o.build, "host/debug", name)

    async def start(self, flash=None):
        """Starts everything, provisions the device and waits for its first message."""
        await self.start_network()
        if flash:
            with open(self.flash, "wb") as f:
                f.write(flash)
        await self.boot(*([] if flash else ["-flash_erase"]))
        await self.device.expect("client unprovisioned")
        self.device.send("courier provision test-1")
        line = await self.device.expect("courier-registration:1:")
        self.register(line)
        await self.server.expect("device ")
        self.device.send(f"courier bind {SERVER_NAME} {self.credential}")
        await self.device.expect("binding 0 to")
        self.ok("the device created its key and has a server")
        await self.server.expect("uplink from ", timeout=120)
        self.ok("key exchange complete, the server shows the first message")

    async def start_network(self):
        self.tool(self.bin("courier-setup"), "--dir", f"{self.dir}/keys", "--name", SERVER_NAME)
        self.server = Lines("server", True)
        await self.server.start(self.bin("courier-server"), "--dir", f"{self.dir}/keys",
                                "--listen", f"{self.address}:{self.port}")
        self.credential = (await self.server.expect("credential ")).split()[1]
        await self.server.expect("https://")

        self.link = Link()
        await self.start_radio()

    def register(self, line):
        """The operator of the server takes this line from the console of the device."""
        self.server.send("/device " + line[line.index("courier-registration:1:"):].strip())

    async def start_radio(self):
        controller = Controller("gateway", link=self.link, public_address="E0:E1:E2:E3:E4:E5")
        self.gateway_controller = controller
        central = Device.with_hci("gateway", Address("E0:E1:E2:E3:E4:E5"), controller, controller)
        await central.power_on()
        self.radio = BridgeRadio(central, controller)
        await self.radio.listen(self.port + 1)
        await self.start_gateway()

    async def start_gateway(self):
        self.gateway = Lines("gateway", True)
        await self.gateway.start(
            self.bin("courier-gateway"), "--ca", f"{self.dir}/keys/ca.pem", "--resolve",
            f"{SERVER_NAME}={self.address}:{self.port}", "--allow-private", "--verbose",
            "--radio-bridge", f"127.0.0.1:{self.port + 1}")
        await self.gateway.expect("radio bridge open")

    async def boot(self, *extra, terminal=False):
        """Starts the device. The port is new: the last one can be in TIME_WAIT. The console is
        on stdin and stdout, or on a pseudo terminal."""
        port = self.port + 2 + self.boots % 8
        self.boots += 1
        self.transport = await open_transport(f"tcp-server:127.0.0.1:{port}")
        self.controller = Controller(
            "device", host_source=self.transport.source,
            host_sink=PacedSink(self.transport.sink), link=self.link,
            public_address="F0:F1:F2:F3:F4:F5")
        self.device = Lines("device", True)
        await self.device.start(self.sim, f"-bt-dev=127.0.0.1:{port}", f"-flash={self.flash}",
                                *([] if terminal else ["-uart_stdinout"]), *extra)
        await self.device.expect("connected to pseudotty" if terminal else self.marker, timeout=20)

    async def provision(self, subject):
        """Provisions a new device as a developer does it: scripts/provision.py on the serial
        port, here the pseudo terminal of native_sim. The device then starts again."""
        await self.boot("-flash_erase", terminal=True)
        line = await self.device.expect("connected to pseudotty")
        p = await asyncio.create_subprocess_exec(
            sys.executable, PROVISION, "--port", re.search(r"/dev/\S+", line).group(0),
            "--subject", subject, "--server", SERVER_NAME, "--server-credential",
            self.credential, cwd=self.dir, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.STDOUT)
        text = (await asyncio.wait_for(p.communicate(), 60))[0].decode()
        for x in text.splitlines():
            print(f"  provision| {x}", flush=True)
        assert p.returncode == 0, text
        self.register(text)
        await self.server.expect("device ")
        await self.power_off()
        await self.boot()

    async def power_off(self):
        """The process ends without notice, or has ended with a reset."""
        await self.device.stop()
        self.controller.le_legacy_advertiser.stop()
        # The gateway sees a supervision timeout.
        for c in list(self.gateway_controller.le_connections.values()):
            self.gateway_controller.on_le_disconnected(c, 0x08)
        self.link.remove_controller(self.controller)
        await self.transport.close()

    async def reset(self, timeout=30):
        """Waits for the reset that the device does by itself."""
        await asyncio.wait_for(self.device.process.wait(), timeout)
        await self.power_off()

    async def bootloader(self):
        """Runs MCUboot on the flash file. Returns its messages."""
        p = await asyncio.create_subprocess_exec(
            f"{self.o.build}/mcuboot/zephyr/zephyr.exe", f"-flash={self.flash}", "-stop_at=60",
            "-no-rt", cwd=self.dir, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.STDOUT)
        text = (await asyncio.wait_for(p.communicate(), 60))[0].decode(errors="replace")
        for line in text.splitlines():
            print(f"  mcuboot| {line}", flush=True)
        return text

    async def alone(self, *extra):
        """Runs the device image without a radio, in simulated time. Returns its messages.

        The run ends with the reset of the device, or after one hour of simulated time.
        """
        p = await asyncio.create_subprocess_exec(
            self.sim, f"-flash={self.flash}", "-no-rt", "-stop_at=3600", *extra, cwd=self.dir,
            stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT)
        text = (await asyncio.wait_for(p.communicate(), 120))[0].decode(errors="replace")
        for line in text.splitlines():
            print(f"  alone| {line}", flush=True)
        return text

    async def status(self, *parts, start=0, timeout=SESSION):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            for line in self.server.lines[start:]:
                if line.startswith("fw-status ") and all(p in line for p in parts):
                    return line
            await asyncio.sleep(0.05)
        raise TimeoutError(f"no fw-status with {parts} within {timeout} s")

    # --- Images and flash file ---------------------------------------------------------------

    def image(self, version, size=60000):
        """An image as MCUboot expects it. The code is random: native_sim does not run it."""
        raw, out = f"{self.dir}/{version}.raw", f"{self.dir}/{version}.bin"
        with open(raw, "wb") as f:
            f.write(secrets.token_bytes(size))
        self.tool("python3", IMGTOOL, "sign", "--key", self.o.build + "/keys/boot.pem",
                  "--version", version, "--header-size", "0x800", "--pad-header",
                  "--align", "16", "--max-align", "16",
                  "--slot-size", hex(SLOT_SIZE), raw, out)
        with open(out, "rb") as f:
            return out, f.read()

    def release(self, image, sequence, key=None):
        out = f"{self.dir}/release-{len(os.listdir(self.dir))}"
        self.tool(self.bin("courier-suit-tool"), "release",
                  "--key", key or self.o.build + "/keys/author.pem", "--image", image,
                  "--sequence", str(sequence), "--vendor", VENDOR,
                  "--class", CLASS, "--out", out)
        return out

    def slot0(self, size):
        with open(self.flash, "rb") as f:
            f.seek(SLOT0)
            return f.read(size)

    def change_new_image(self):
        """An attacker with access to the memory changes one bit of the new image."""
        with open(self.flash, "r+b") as f:
            f.seek(SLOT1 + SECTOR + 30000)
            b = f.read(1)[0]
            f.seek(-1, os.SEEK_CUR)
            f.write(bytes([b ^ 1]))

    async def stop(self):
        for p in (self.device, self.gateway, self.server):
            if p:
                await p.stop()
