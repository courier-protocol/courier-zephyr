# Courier SDK for Zephyr

A device with Bluetooth alone cannot reach a server on the internet. This SDK is
for devices with the operating system Zephyr. With it, a device gives its
messages to any nearby Courier gateway, and the gateway carries them to the
server.

The gateway can belong to a stranger, so the device encrypts each message for
its server. The gateway can also be absent, so the messages wait in the device
until one comes. The device needs no IP stack and no pairing. In an application
this is all:

```c
#include <courier/client.h>

int main(void)
{
	courier_client_start(NULL);
	courier_client_wait_ready(K_FOREVER);
	courier_client_send_text("hello", "hello 0", on_result, NULL);
	return 0;
}
```

If you do not know Courier yet, read the
[introduction](../courier/docs/introduction.md) and
[the journey of a message](../courier/docs/journey.md) in the courier repository
first. The links to it work if both repositories are in the same directory, as
the quick start below needs it.

## State

**Experimental.** The protocol and this implementation have no cryptographic
review. Do not use them in a product.

On 2026-12-25 the SDK worked over real Bluetooth on one board, a Thingy:53
(nRF5340) with the nRF Connect SDK 3.3.0. Messages, commands, a signed firmware
update, the return to the old firmware and crash reports passed through a
Raspberry Pi 3B to a public server. Nothing ran on an nRF54L15 yet: its images
build, and the other tests run in simulation. All limits are in
[Security and limits](docs/security.md).

## Requirements

- Docker, Git,
  [west](https://docs.zephyrproject.org/latest/develop/west/install.html)
- The [courier](https://codeberg.org/fschuette/courier) repository with its Rust
  code (`crates/`), beside this repository

**Look for `courier/crates/courier-zephyr` before you start.** The SDK builds
nothing without this directory. Clone the courier repository beside this one.

If you have the code in another place, set `COURIER_CORE_DIR` to its path. You do
not have to change `west.yml`. Its entry for the courier repository is inactive,
because that repository contains an older Zephyr module.

## Quick start without hardware

Create a directory for the workspace, for example `courier-ws`, and put your
copies of both repositories into it. The quick start does not load them:

```
courier-ws/
  courier/               protocol core in Rust, server, gateway
  courier-zephyr-sdk/    this repository
```

Load Zephyr, once:

```
cd courier-ws
west init -l courier-zephyr-sdk
west update --narrow -o=--depth=1
```

Run the sample `hello`:

```
courier-zephyr-sdk/scripts/demo.sh hello
```

The workspace must be in a directory that Docker shares with containers, on
macOS usually the home directory. The script starts a container and builds the
sample for `native_sim`, the simulation of Zephyr. Then it starts a server and a
gateway and connects them with virtual Bluetooth controllers. At last it gives
the device its keys and its server. The first run loads the toolchains. A run
from nothing took 8 minutes on a Mac with 2 CPUs for Docker. Then the output
contains:

```
  server| device d43b7acf5035055f
  device| [00:00:00.340,000] <inf> courier: client connecting
  device| [00:00:00.720,000] <inf> hello: sending "hello 0"
  device| [00:00:00.720,000] <inf> courier: client ready
  server| uplink from d43b7acf5035055f to /hello: hello 0
  device| [00:00:00.780,000] <inf> hello: hello 0: received by the server
```

Ctrl-C ends the demo, but not the container. Its name is `courier-sdk`, and it
runs for at most 24 hours. The guides use it with `docker exec` to build and to
test. `scripts/container.sh` starts it again. `scripts/container.sh --remove`
removes it, and the loaded toolchains stay in a Docker volume.

If you have a west workspace with the same Zephyr revision, skip `west` and pass
its path: `courier-zephyr-sdk/scripts/demo.sh hello <workspace>`.

The next step is a board. [First device](../courier/docs/first-device.md) in the
courier repository goes with you through all steps: server, gateway, image and
keys. After that, [Getting started](docs/getting-started.md) shows how to build
an application of your own.

## Samples

The samples build on each other, so start with the first:

| Sample | Shows |
|--------|-------|
| [hello](samples/hello) | Start, connection, a message with its result |
| [telemetry](samples/telemetry) | Sensor values, several per message, collected without a gateway |
| [command](samples/command) | Requests of the server: a command and a setting |
| [diagnostics](samples/diagnostics) | Report with addresses and log lines after a crash |
| [fw_update](samples/fw_update) | Signed firmware update with trial boot and return to the old image |
| [dovecave](samples/dovecave) | Complete device for the server Dovecave: values, commands, configuration, updates, crash reports |

| Board | State |
|-------|-------|
| `native_sim/native/64` | Built and tested end to end |
| `nrf54l15dk/nrf54l15/cpuapp` | Built. Not run on hardware |
| Thingy:53 (`thingy53/nrf5340/cpuapp`) | Only the sample `dovecave` has a configuration for it. Its source ran on this board over real Bluetooth, with nRF Connect SDK 3.3.0. |

## Documentation

Read the guides in this order:

1. [Getting started](docs/getting-started.md): own application, own board
2. [Concepts](docs/concepts.md): states of the client, life of a message,
   requests of the server
3. [Provisioning](docs/provisioning.md): identity and server of a device
4. [Firmware update](docs/firmware-update.md): what the maker of a product
   decides
5. [Security and limits](docs/security.md)

The other pages are references. They are short and expect that you know Zephyr.
The [glossary](../courier/docs/glossary.md) explains their terms.

- [API](docs/api.md): functions and options
- [Diagnostics](docs/diagnostics.md): crash reports. The quick start and section
  1 are for the developer of a device, sections 2 to 5 for the developer of a
  server.
- [Porting](docs/porting.md): requirements for boards and chips
- [Extending](docs/extending.md): a service layer on top of the SDK
- [Testing](docs/testing.md): the tests of this repository

## Repository

```
include/courier/   client.h (start here), courier.h (complete interface), diagnostics.h
src/               client, C glue, Bluetooth, storage and MCUboot ports, diagnostics, shell
samples/           six samples
tests/             tests of the module
scripts/           demo, provisioning, keys, builds, tests, ci.sh
west.yml           pinned Zephyr revision
```

License: [Apache-2.0](LICENSE).
