# Courier library for Zephyr

A device with Bluetooth alone cannot reach a server on the internet. This library
is for devices with the operating system Zephyr. With it, a device gives its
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

On 2026-12-25 the code of this library worked over real Bluetooth on one board, a Thingy:53
(nRF5340) with the nRF Connect SDK 3.3.0. Messages, commands and a signed
firmware update passed through a Raspberry Pi 3B to a public server. The library
and the Dovecave SDK were one repository then. The divided code ran in simulation
only. Nothing ran on an nRF54L15 yet: its images
build, and the other tests run in simulation. All limits are in
[Security and limits](docs/security.md).

## Requirements

- Docker, Git,
  [west](https://docs.zephyrproject.org/latest/develop/west/install.html)
- The [courier](https://codeberg.org/fschuette/courier) repository with its Rust
  code (`crates/`), beside this repository

**Look for `courier/crates/courier-zephyr` before you start.** The library builds
nothing without this directory. `west update` loads the courier
repository beside this one. If you have the code in another place, set
`COURIER_CORE_DIR` to its path.

## Quick start without hardware

Create a directory for the workspace, for example `courier-ws`, and put your
copies of both repositories into it:

```
courier-ws/
  courier/               protocol core in Rust, server, gateway
  courier-zephyr/        this repository
```

Load Zephyr, once:

```
cd courier-ws
west init -l courier-zephyr
west update --narrow -o=--depth=1
```

Run the sample `hello`:

```
courier-zephyr/scripts/demo.sh hello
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

Ctrl-C ends the demo, but not the container. Its name is `courier-zephyr`, and it
runs for at most 24 hours. The guides use it with `docker exec` to build and to
test. `scripts/container.sh` starts it again. `scripts/container.sh --remove`
removes it, and the loaded toolchains stay in a Docker volume.

If you have a west workspace with the same Zephyr revision, skip `west` and pass
its path: `courier-zephyr/scripts/demo.sh hello <workspace>`.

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

| Board | State |
|-------|-------|
| `native_sim/native/64` | Built and tested end to end |
| `nrf54l15dk/nrf54l15/cpuapp` | Built. Not run on hardware |
| Thingy:53 (`thingy53/nrf5340/cpuapp`) | No configuration here. The sample `dovecave` of the Dovecave SDK has one. |

## Firmware update and crash reports

This library transports messages. It verifies a signed firmware update, but it
does not install one, and it makes no crash reports. The
[Dovecave SDK](../dovecave-zephyr-sdk/README.md) adds both, together with
telemetry and configuration. It is open source too and uses this library.

To build a device management of your own, read
[Extending](docs/extending.md).

## Documentation

Read the guides in this order:

1. [Getting started](docs/getting-started.md): own application, own board
2. [Concepts](docs/concepts.md): states of the client, life of a message,
   requests of the server
3. [Provisioning](docs/provisioning.md): identity and server of a device
4. [Security and limits](docs/security.md)

The other pages are references. They are short and expect that you know Zephyr.
The [glossary](../courier/docs/glossary.md) explains their terms.

- [API](docs/api.md): functions and options
- [Porting](docs/porting.md): requirements for boards and chips
- [Extending](docs/extending.md): a service layer or a device management on top of the library
- [Testing](docs/testing.md): the tests of this repository

## Repository

```
include/courier/   client.h (start here), courier.h (complete interface),
                   extension.h and firmware.h (for a library on top)
src/               client, C glue, Bluetooth and storage ports, shell
samples/           three samples
tests/             tests of the module
scripts/           demo, provisioning, builds, tests, ci.sh
west.yml           pinned Zephyr revision
```

License: [Apache-2.0](LICENSE).
