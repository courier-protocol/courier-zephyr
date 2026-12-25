# API

Most applications use `courier/client.h`. The header documents every function.
This page is the overview.

## Client

| Function | Task |
|----------|------|
| `courier_client_start(config)` | Starts Bluetooth and the stack. `config` may be NULL. |
| `courier_client_state()` | `STOPPED`, `UNPROVISIONED`, `CONNECTING`, `READY` |
| `courier_client_state_name(state)` | Name for a log line |
| `courier_client_wait_ready(timeout)` | Blocks until `READY` |

`struct courier_client_config` has the callback `state_changed`, its `user_data`
and, with firmware update, `self_test`.

`courier_client_start()` calls `bt_enable()` only if Bluetooth is not ready. An
application with other Bluetooth functions or with `CONFIG_BT_SETTINGS` starts the
host itself before.

## Messages

| Function | Task |
|----------|------|
| `courier_client_send_text(path, text, cb, user_data)` | POST with a text |
| `courier_client_send(path, format, data, len, cb, user_data)` | POST with any content |
| `courier_client_send_message(message)` | Also method and lifetime |
| `courier_result_ok(result)` | True if the server answered 2.xx |

The callback gets `struct courier_result`: `status` 0 or `-ETIMEDOUT`, the CoAP
`code` and the payload of the answer. The callback is not stored. After a
restart the stack still delivers older messages, and their result is only logged.

Path and payload share about 500 bytes. CBOR saves space:
`COURIER_FORMAT_CBOR` with the zcbor library of Zephyr.

## Requests of the server

```c
static uint8_t set_led(const struct courier_request *request,
		       struct courier_response *response, void *user_data)
{
	...
	return COURIER_CODE_CHANGED;
}
COURIER_RESOURCE_DEFINE(led, "led", COURIER_CODE_POST, COURIER_FRESH_ACTION_S, set_led, NULL);
```

The server can send requests only after the first message of the device. See
[concepts](concepts.md).

One definition per path and method, in any source file. `courier_respond()` and
`courier_respond_text()` write the payload of the answer.

Freshness: `COURIER_FRESH_ACTION_S` (30 s) for an effect in the world,
`COURIER_FRESH_STATE_S` (1 day) for a value that a later one corrects, 0 only for a
GET without a side effect. The build refuses 0 for other methods.

## Records

`courier_data_store()`, `courier_data_load()` and `courier_data_remove()` keep small
records of the application, up to 512 bytes. They may be called from a handler. A
setting is then stored before the server gets the confirmation. The records
are not encrypted.

## Diagnostics

With `CONFIG_COURIER_DIAGNOSTICS=y` the device sends a report after a crash. The
application calls nothing for it. `courier/diagnostics.h` has these functions:

| Function | Task |
|----------|------|
| `courier_diagnostics_enable(on)` | Switch for the user of the device, stored |
| `courier_diagnostics_status(out)` | Waiting messages, crashes without a report |
| `courier_diagnostics_log_send()` | Sends the last log lines without a crash |
| `courier_diagnostics_capture(reason, esf)` | For a fatal error handler of the application |

Content, options and limits: [diagnostics](diagnostics.md).

## Threads and callbacks

- Handlers and callbacks run in the Courier thread. They return within a few
  milliseconds. Longer work belongs in a work queue.
- In a callback the send functions return `-EBUSY`. `courier_client_state()`,
  `courier_respond()` and `courier_data_*()` work.
- `self_test` runs in the thread that called `courier_client_start()`.
- Do not call the API from an interrupt or from the system work queue.

## Complete interface

`courier/courier.h` is the layer below: several bindings, claim, provisioning
from C, state of the update. With `CONFIG_COURIER_CLIENT=n` an application uses it
alone. Provisioning, record and status functions work with both. Do not call
`courier_start()` in an application that uses the client.

## Kconfig

| Option | Default | Task |
|--------|---------|------|
| `CONFIG_COURIER` | n | The stack. Selects Bluetooth. |
| `CONFIG_COURIER_CLIENT` | y | `client.h` |
| `CONFIG_COURIER_CLIENT_RESET_ON_START_FAILURE` | y with update | Reset 10 s after a failed start |
| `CONFIG_COURIER_SHELL` | y with shell | Commands `courier ...` |
| `CONFIG_COURIER_FW_UPDATE` | n | [Firmware update](firmware-update.md) |
| `CONFIG_COURIER_DIAGNOSTICS` | n | [Crash reports](diagnostics.md) |
| `CONFIG_COURIER_DIAGNOSTICS_LOG` | n | Last log lines in the report |
| `CONFIG_COURIER_THREAD_STACK_SIZE` | 28672, 32768 with update | Measured in QEMU, see `Kconfig` |
