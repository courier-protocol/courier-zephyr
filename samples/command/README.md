# Command

The server sends requests to the device:

| Request | Effect | Freshness |
|---------|--------|-----------|
| `POST identify` | LED on for `1` to `300` seconds | 30 s |
| `PUT interval` | Setting, `10` to `86400`. Kept across a restart. | 1 day |
| `GET interval` | Reads the setting | none |

After each start the device reports the setting (`POST interval`). This message is
necessary: the server can send requests only after the first message of a device.

It shows `COURIER_RESOURCE_DEFINE`, a work item for the time after the answer and
`courier_data_store()`. The sample only stores the setting. It has no other effect.

## Build and run

Without hardware, in the workspace of the [quick start](../../README.md):

```
courier-zephyr-sdk/scripts/demo.sh command
```

nRF54L15 DK (built, not run on hardware):

```
west build -b nrf54l15dk/nrf54l15/cpuapp courier-zephyr-sdk/samples/command
```

Then provision the device: [docs/provisioning.md](../../docs/provisioning.md).

In the demo, type requests for the server. The answer comes with the next contact,
usually within a minute. A `PUT` or `POST` needs a challenge first, so a `GET` that is sent at
the same time can be answered before it:

```
/put interval 60
/get interval
/post identify 5
```
