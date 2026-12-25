# Telemetry

Measures the temperature every 10 s and sends 6 values in one message to the path
`temp`:

```
21.50
21.75
...
```

One message for several values saves connections. Without a gateway the values
collect in the device: 8 messages in the queue of the stack, then 60 values in RAM.
The oldest value goes first. A message expires after 24 h.

The nRF54L15 uses its chip temperature sensor, `native_sim` a simulated value.
Replace `src/sensor.c` with your sensor.

## Build and run

Without hardware, in the workspace of the [quick start](../../README.md):

```
courier-zephyr-sdk/scripts/demo.sh telemetry
```

nRF54L15 DK (built, not run on hardware):

```
west build -b nrf54l15dk/nrf54l15/cpuapp courier-zephyr-sdk/samples/telemetry
```

Then provision the device: [docs/provisioning.md](../../docs/provisioning.md).
