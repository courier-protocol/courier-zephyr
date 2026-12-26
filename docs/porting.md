# Porting to a board

A board needs:

| Part | Requirement |
|------|-------------|
| Bluetooth | Zephyr host with a controller for LE peripheral, one connection |
| Random numbers | `CONFIG_CSPRNG_ENABLED`. The build fails without it. |
| Flash | A partition for Courier alone |
| Memory | About 350 KB flash and 85 KB RAM for `hello` with shell and log on the nRF54L15 |
| Rust target | See below |

**Partition.** The module takes the node label `courier_partition`, or
`storage_partition` if the first does not exist. No other code may write to it. A
second NVS instance can lose confirmed records, and the stack could then use a key
and nonce twice. The settings subsystem uses `storage_partition` by default: the
build fails if both have the same one. Add a `courier_partition` then. Example:
`tests/storage/settings.overlay`. The build cannot detect other users.

**Rust target.** `CMakeLists.txt` derives it from the CPU: Cortex-M4, M7, M33,
M35P and M55, and the host for `native_sim`. The floating point ABI must match:
`CONFIG_FPU=y` selects the hard-float target (`thumbv8m.main-none-eabihf` for
the nRF54L15). Install the target with `rustup target add`. Only the nRF54L15,
`mps2/an521` and `native_sim` are built by the tests.

**Storage.** NVS with a CRC-32 per record. ZMS was the first choice for RRAM. It can
lose a confirmed write if the power fails (zephyrproject-rtos/zephyr issue
121616, open on 2026-12-23).

**Firmware update.** The library has no port for it. The requirements of the
Dovecave SDK are in its
[porting guide](https://github.com/dovecave-io/dovecave-zephyr-sdk/blob/main/docs/porting.md).

**Stack.** `CONFIG_COURIER_THREAD_STACK_SIZE` was measured on a Cortex-M33 without
FPU in QEMU. Measure on your board with `CONFIG_THREAD_ANALYZER`.

**native_sim.** Bluetooth over a virtual controller needs
`CONFIG_BT_HCI_ACL_FLOW_CONTROL=n`. `samples/common/native_sim_rram.dtsi` gives
the flash simulator the properties of RRAM.
