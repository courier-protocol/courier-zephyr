# Changelog

## Unreleased

First version. The code comes from the directory `zephyr/` of the courier
repository and from the repository `courier-zephyr-sdk`.

Added:

- `courier/client.h`: start, state, messages with a result callback, resources and
  state observers that are defined at build time
- `courier/extension.h`: hooks and messages over a restart, for a library on top
- `courier/firmware.h`: the interface between the verification of a firmware
  update and the code that installs it
- Samples `hello`, `telemetry`, `command`
- `scripts/provision.py`, `scripts/demo.sh`, `scripts/ci.sh`
- `west.yml` with the tested Zephyr revision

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
