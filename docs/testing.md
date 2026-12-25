# Testing

```
scripts/ci.sh [west workspace]
```

The script starts a container, runs all steps and removes the container. Single
steps, in a running container of `container.sh`:

```
docker exec courier-sdk /courier-ws/courier-zephyr-sdk/scripts/test-module.sh [test...]
docker exec courier-sdk /courier-ws/courier-zephyr-sdk/scripts/test-samples.sh [scenario...]
docker exec courier-sdk /courier-ws/courier-zephyr-sdk/scripts/build-boards.sh
```

`JOBS` sets the number of parallel tests, default 2. The logs are in
`/cache/sdk-build`.

| Step | Test | Content |
|------|------|---------|
| Module | `storage`, `_nor`, `_settings`, `_shared` | Storage contract, loss of power at every write block, settings on another partition, refusal of a shared partition |
| Module | `ble_port` | Bluetooth port with a controller in the test |
| Module | `interface` | C interface, calls from callbacks, random frames |
| Module | `client` | `client.h` without a gateway: states, observers, full queue, expired messages |
| Module | `power_cut` | The process ends at every 16-byte line of the storage |
| Module | `diagnostics` | Crash and log messages against the test vectors, division of a log, log recorder |
| Module | `diagnostics_reset` | Reports over many resets: answers of a server, repeated crashes, loss of power at every 16-byte line, damaged RAM |
| Module | `diagnostics_trace` | Seventeen ways to crash on a Cortex-M33 in QEMU, addresses compared with the ELF file |
| Module | `stack` | Stack use on a Cortex-M33 in QEMU up to a firmware transfer |
| Samples | `hello`, `telemetry`, `command` | The samples against `courier-gateway` and `courier-server` |
| Samples | `update`, `trial`, `refusal`, `attack` | `fw_update` with MCUboot: complete update, failed trial, foreign signature, changed image |
| Samples | `diagnostics` | Crash on command, report and log at the server, request of the log, reset cause watchdog, switch of the user |
| Boards | all samples | nRF54L15 images with MCUboot, field variant, crash reports with MCUboot, sizes |

The simulation uses the gateway and server programs of the courier repository.
The radio is two virtual controllers (Bumble). They have no radio errors and no
real timing.
