# Testing

```
scripts/ci.sh [west workspace]
```

The script starts a container, runs all steps and removes the container. The
workflow `ci` runs the same steps on GitHub, each one in its own job:

| Step | Content |
|------|---------|
| `refs` | The references in `west.yml`: a release needs released versions. On `main` and in a pull request a commit from the `main` of the other repository is permitted too. Also `scripts/provision.py` with a simulated shell |
| `twister` | Tests with a `testcase.yaml` on `native_sim`, and builds of all samples for `native_sim` and the nRF54L15 DK |
| `module` | The tests that Twister does not contain |
| `samples` | The samples against the gateway and the server |

`scripts/ci.sh --steps "refs twister"` runs only these steps. Single
steps, in a running container of `container.sh`:

```
docker exec courier-zephyr /courier-ws/courier-zephyr/scripts/test-module.sh [test...]
docker exec courier-zephyr /courier-ws/courier-zephyr/scripts/test-samples.sh [scenario...]
docker exec courier-zephyr /courier-ws/courier-zephyr/scripts/build-boards.sh
docker exec courier-zephyr /courier-ws/courier-zephyr/scripts/test-twister.sh
```

`JOBS` sets the number of parallel tests, default 2. The logs are in
`/cache/build`.

| Step | Test | Content |
|------|------|---------|
| Module | `storage`, `_nor`, `_settings`, `_shared` | Storage contract, loss of power at every write block, settings on another partition, refusal of a shared partition |
| Module | `ble_port` | Bluetooth port with a controller in the test |
| Module | `interface` | C interface, calls from callbacks, random frames |
| Module | `client` | `client.h` without a gateway: states, observers, full queue, expired messages |
| Module | `power_cut` | The process ends at every 16-byte line of the storage |
| Module | `extension` | `extension.h` over restarts: hooks, refused start, messages of an earlier start, fatal errors |
| Module | `stack` | Stack use on a Cortex-M33 in QEMU up to a firmware transfer. The test has the functions of `firmware.h` for two slots in simulated flash. |
| Samples | `hello`, `telemetry`, `command` | The samples against `courier-gateway` and `courier-server` |
| Boards | all samples | nRF54L15 images, sizes |

The tests of the firmware update with MCUboot are in the Dovecave SDK. They use
`scripts/sim/harness.py` of this repository.

The simulation uses the gateway and server programs of the courier repository.
The radio is two virtual controllers (Bumble). They have no radio errors and no
real timing.
