<p align="center">
  <img src=".github/assets/banner.png" alt="Courier for Zephyr" width="100%">
</p>

<p align="center">
  <a href="docs/getting-started.md">Getting started</a>
  · <a href="docs/concepts.md">Concepts</a>
  · <a href="docs/api.md">API</a>
  · <a href="samples">Samples</a>
  · <a href="https://github.com/courier-protocol/courier">Protocol</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/license-Apache--2.0-00747a" alt="License: Apache-2.0">
  <img src="https://img.shields.io/badge/status-alpha-b83219" alt="Status: alpha">
  <img src="https://img.shields.io/badge/Zephyr-module-1f3148" alt="Zephyr module">
</p>

Courier for Zephyr is a library. It lets a Bluetooth device send messages to a
server on the internet without an internet connection of its own. Any Courier
gateway near the device carries the messages. The library encrypts each message
for the server, and the gateway cannot read it.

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

> [!WARNING]
> This library is alpha software. No independent expert examined its
> cryptography. Do not use it to protect real data.

## Features

- **End-to-end encryption.** The device and the server make the keys with EDHOC.
  OSCORE protects each message.
- **Offline operation.** The device stores its messages until a gateway comes.
- **No pairing and no IP stack.** The device uses only Bluetooth Low Energy.
- **Messages in both directions.** The server can send commands and settings.
- **Background discovery on iOS.** The device sends a wake advertisement while a
  message waits.

## Quick start

You do not need hardware for this procedure. You need Docker, Git and
[west](https://docs.zephyrproject.org/latest/develop/west/install.html).

1. Make a workspace and get the code.

   ```
   mkdir courier-ws && cd courier-ws
   git clone https://github.com/courier-protocol/courier-zephyr
   west init -l courier-zephyr
   west update --narrow -o=--depth=1
   ```

2. Start the sample `hello`.

   ```
   courier-zephyr/scripts/demo.sh hello
   ```

The script builds the sample for `native_sim`, the simulation of Zephyr. It
starts a server and a gateway, and it connects them with virtual Bluetooth
controllers. The first start took 8 minutes on a Mac with 2 CPUs for Docker. The
output then contains these lines:

```
  device| [00:00:00.720,000] <inf> hello: sending "hello 0"
  server| uplink from d43b7acf5035055f to /hello: hello 0
  device| [00:00:00.780,000] <inf> hello: hello 0: received by the server
```

Press Ctrl-C to stop the demo. The container `courier-zephyr` continues to run
for a maximum of 24 hours. To remove it, use
`courier-zephyr/scripts/container.sh --remove`.

> [!NOTE]
> Docker must have access to the workspace directory. On macOS, use a directory
> in your home directory.

To use a board, do the procedure in
[First device](https://github.com/courier-protocol/courier/blob/main/docs/first-device.md).

## Samples

| Sample | Function |
|--------|----------|
| [hello](samples/hello) | Connects to a server and sends a message |
| [telemetry](samples/telemetry) | Collects sensor values and sends more than one value in a message |
| [command](samples/command) | Receives a command and a setting from the server |

## Supported boards

| Board | State |
|-------|-------|
| `native_sim/native/64` | Tests pass from end to end |
| `thingy53/nrf5340/cpuapp` | Operates on hardware. The [Dovecave SDK](https://github.com/dovecave-io/dovecave-zephyr-sdk) has the configuration |
| `nrf54l15dk/nrf54l15/cpuapp` | The build passes. No test on hardware |

## Documentation

| Document | Content |
|----------|---------|
| [Getting started](docs/getting-started.md) | Add the library to your application and your board |
| [Concepts](docs/concepts.md) | States of the client and life of a message |
| [Provisioning](docs/provisioning.md) | Identity and server of a device |
| [API](docs/api.md) | Functions and options |
| [Porting](docs/porting.md) | Requirements for boards and chips |
| [Extending](docs/extending.md) | Build device management on top of the library |
| [Testing](docs/testing.md) | Tests of this repository |
| [Security and limits](docs/security.md) | Known limits and open points |
| [Changelog](CHANGELOG.md), [Release](RELEASING.md) | Changes of each version, procedure of a release |

## Related projects

| Project | Function |
|---------|----------|
| [courier](https://github.com/courier-protocol/courier) | Protocol specification, server and gateway in Rust |
| [courier-mobile](https://github.com/courier-protocol/courier-mobile) | Gateway library for phone apps |
| [courier-inspector](https://github.com/courier-protocol/courier-inspector) | Records and shows Courier traffic |
| [dovecave-zephyr-sdk](https://github.com/dovecave-io/dovecave-zephyr-sdk) | Adds firmware updates, crash reports and measurements to this library |

## Contribute

Read the [contribution guide](https://github.com/courier-protocol/.github/blob/main/CONTRIBUTING.md) before you
open a pull request. To report a vulnerability, follow the
[security policy](https://github.com/courier-protocol/.github/blob/main/SECURITY.md). Do not open a public issue
for a vulnerability.

## License

This repository has the license [Apache-2.0](LICENSE).
