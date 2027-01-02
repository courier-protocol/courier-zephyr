# Changelog

The version is in the file `VERSION`. Below 1.0 each version can change the
interfaces.

## 0.3.0

Alpha software. Tested with Zephyr df244464c2b6 on `native_sim`, and on 2 January 2027
with one Thingy:53 over real Bluetooth. The images for the nRF54L15 DK build, but had no
test on hardware.

This version needs the core of version 0.3.0. `west.yml` names it. It has version 3 of the
C interface (`courier_rs_abi_version()`). An application of 0.2.0 builds without a change.
A device with this version works with a server and a gateway of 0.1.0 and 0.2.0.

Added:

- `CONFIG_COURIER_ADV_INTERVAL_IDLE_US`: advertising interval without queued messages. The
  default is 1285 ms, as before. With a shorter interval a request of the server arrives
  earlier, and the radio needs more energy.

## 0.2.0

Alpha software. Tested with Zephyr df244464c2b6 on `native_sim`. The images for the
nRF54L15 DK build, but had no test on hardware.

This version needs the core of version 0.2.0. `west.yml` names it. An application of
0.1.0 builds without a change. A device with this version works with a server and a
gateway of 0.1.0.

Added:

- `CONFIG_COURIER_RECOVERY_AFTER_401_HOURS`, 1 to 24: hours without the server before the
  device makes a new context after the server lost its contexts, for example after a
  restore from a backup. The default is 24, as before. A shorter time restores the
  connection earlier. During the new handshake the device shows a constant identifier, so
  keep 24 for a device that a person carries. The value should not be below the
  reporting interval.
- `courier_recovery_after_401_set()`: the same at run time, for example with the
  reporting interval. The device does not keep the value over a restart.
- `courier_bind_with_reserve()`, and a second credential for `courier bind` and
  `scripts/provision.py`: the device also accepts the reserve key of the server. Both
  keys have equal rights at the device (Section 8.6 of the specification).

Changed:

- The shell needs 1024 bytes more RAM. The default of `CONFIG_SHELL_CMD_BUFF_SIZE` is 1024
  instead of 512, because `courier bind` can have two credentials, and the shell has two
  buffers of this size. A product that does not set a second credential in the shell
  can set 512.

Corrected in the core:

- After a recovery, messages under the lost context filled the queue of the device. The
  device now ends them, and the application gets the result `-ETIMEDOUT`.

## 0.1.0

First release. Alpha software. Tested with Zephyr df244464c2b6 on `native_sim`. The
images for the nRF54L15 DK build, but had no test on hardware.

The code comes from the directory `zephyr/` of the courier
repository and from the repository `courier-zephyr-sdk`.

Added:

- `courier/client.h`: start, state, messages with a result callback, resources and
  state observers that are defined at build time
- `courier/extension.h`: hooks and messages over a restart, for a library on top
- `courier/firmware.h`: the interface between the verification of a firmware
  update and the code that installs it
- Samples `hello`, `telemetry`, `command`
- `scripts/provision.py`, `scripts/demo.sh`, `scripts/ci.sh`
- `west.yml` with the tested Zephyr revision and a released version of the core
- `scripts/check-refs.sh` shows an outdated reference to the core

Corrected:

- `scripts/container.sh` works on Linux. Before, west in the container refused the
  workspace of another user.
- `scripts/demo.sh` builds the server and the gateway on x86-64. Before, the linker
  found the 32-bit libraries of the container.
- The test `interface` accepts the wake advertisement.

Changed against `courier-zephyr-sdk`:

- The name of the Zephyr module is `courier-zephyr`
- The installation of firmware updates with MCUboot, the crash reports and the
  samples `diagnostics`, `fw_update` and `dovecave` are in the repository
  `dovecave-zephyr-sdk`
- `struct courier_client_config` has no `self_test`, and the shell has no command
  `courier fw`
- The options `CONFIG_COURIER_DIAGNOSTICS*` and `CONFIG_COURIER_FW_*` have the
  prefix `CONFIG_DOVECAVE_` in the other repository, except
  `CONFIG_COURIER_FW_UPDATE`
- The scripts use `COURIER_CONTAINER`, `COURIER_CACHE` and `COURIER_BUILD` in
  place of the names with `COURIER_SDK_`. The container has the name
  `courier-zephyr`
