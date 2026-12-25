# Hello

Sends `hello <number>` to the path `hello` of the server once per minute and logs
the answer. Start with this sample.

It shows `courier_client_start()`, `courier_client_wait_ready()` and
`courier_client_send_text()` with a result callback.

## Build and run

Without hardware, in the workspace of the [quick start](../../README.md):

```
courier-zephyr-sdk/scripts/demo.sh hello
```

nRF54L15 DK (built, not run on hardware):

```
west build -b nrf54l15dk/nrf54l15/cpuapp courier-zephyr-sdk/samples/hello
```

Then provision the device: [docs/provisioning.md](../../docs/provisioning.md).

## Output

```
[00:00:00.340,000] <inf> courier: client connecting
[00:00:00.720,000] <inf> hello: sending "hello 0"
[00:00:00.720,000] <inf> courier: client ready
[00:00:00.780,000] <inf> hello: hello 0: received by the server
[00:01:00.730,000] <inf> hello: sending "hello 1"
[00:01:01.300,000] <inf> hello: hello 1: received by the server
```
