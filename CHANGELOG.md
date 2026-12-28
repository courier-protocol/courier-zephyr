# Changelog

The version is in the file `VERSION`. Below 1.0 each version can change the
interfaces.

## Unreleased

Added:

- `CONFIG_COURIER_RECOVERY_AFTER_401_HOURS`: time before a new handshake after the
  server lost its contexts. It needs a core with `T_401` as a setting.
- `courier_recovery_after_401_set()`: the same at run time, for example with the
  reporting interval.
- `courier_bind_with_reserve()`, and a second credential for `courier bind` and
  `scripts/provision.py`: the device also accepts the reserve key of the server. It
  needs a core with `courier_rs_bind2()`. Both keys have equal rights at the device
  (Section 8.6 of the specification).

Changed:

- The default of `CONFIG_SHELL_CMD_BUFF_SIZE` is 1024 instead of 512, because
  `courier bind` can have two credentials. The shell has two buffers of this size, so
  it needs 1024 bytes more RAM. A product that does not set a second credential in the
  shell can set 512.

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
