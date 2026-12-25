# Changelog

## Unreleased

First version. The module comes from the directory `zephyr/` of the courier
repository.

Added:

- `courier/client.h`: start, state, messages with a result callback, resources and
  state observers that are defined at build time
- Samples `hello`, `telemetry`, `command`, `diagnostics`, `fw_update`, `dovecave`
- `CONFIG_COURIER_DIAGNOSTICS`: a report after a crash with reason, thread, return addresses,
  build ID and version. `CONFIG_COURIER_DIAGNOSTICS_LOG` adds the last log lines. Both are off by
  default. `courier/diagnostics.h` has a switch for the user. Tested on `native_sim`, in QEMU and
  on an nRF5340 (Thingy:53) with nRF Connect SDK 3.3
  The application records 4080 to 4090 belong to it
- `fw_update`: `SB_CONFIG_SAMPLE_DIAGNOSTICS` for crash reports with MCUboot
- `scripts/provision.py`, `scripts/demo.sh`, `scripts/fw-keys.sh`, `scripts/ci.sh`
- `west.yml` with the tested Zephyr revision
- Kconfig: author keys, vendor, class and sequence number of the firmware update

Changed against `zephyr/` of the courier repository:

- With diagnostics on, `courier_port_fatal()` ends in `k_panic()` instead of `sys_reboot()`
- `CONFIG_COURIER` selects Bluetooth and sets its buffer sizes
- The Rust core is a separate checkout: `COURIER_CORE_DIR`
- The name of the Zephyr module is `courier-zephyr-sdk`
