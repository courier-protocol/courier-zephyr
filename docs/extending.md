# Extending: a service layer

The library transports messages. It defines no telemetry format, no configuration
model and no command set. A cloud service or a product family that wants one puts it
into a library on top. The application then uses the library and keeps
`courier_client_start()`.

Two definitions work from any source file, without a change of the application:

| Macro | Use |
|-------|-----|
| `COURIER_RESOURCE_DEFINE` | Paths that the service requests, for example its configuration |
| `COURIER_STATE_OBSERVER_DEFINE` | Reaction to a state, for example a first message with version and board |

```c
/* service.c: a library in a Zephyr module of its own */
static void announce_fn(struct k_work *work)
{
	/* Service queue, because the send functions refuse calls from a callback. */
	courier_client_send("svc/hello", COURIER_FORMAT_CBOR, buf, len, NULL, NULL);
}

static void on_state(enum courier_client_state state, void *user_data)
{
	if (state == COURIER_CLIENT_READY) {
		k_work_submit_to_queue(&service_queue, &announce);
	}
}
COURIER_STATE_OBSERVER_DEFINE(svc_state, on_state, NULL);
COURIER_RESOURCE_DEFINE(svc_config, "svc/config", COURIER_CODE_PUT, COURIER_FRESH_STATE_S,
			on_config, NULL);
```

Rules for a library:

- Use a path prefix of your own.
- Use record identifiers of `courier_data_store()` that the application does not
  use, and document the range. The Dovecave SDK uses 4080 to 4090 and the paths
  `diag` and `dc`.
- Use a work queue of your own. The system work queue must not wait for the
  Courier thread.
- If the library is a static library without a referenced symbol, link it with
  `zephyr_library()`: Zephyr then keeps its definitions.

## A device management

Firmware updates and crash reports need more than messages. Two headers give a
library this access. An application does not use them. The
[Dovecave SDK](https://github.com/dovecave-io/dovecave-zephyr-sdk/blob/main/README.md) is built on them and is an
example.

### Hooks and messages over a restart

`courier/extension.h` needs `CONFIG_COURIER_EXTENSION`. The library on top selects
the option.

```c
COURIER_EXTENSION_DEFINE(my_management, prepare, started, poll, fatal);
```

| Function | When it runs | Thread |
|----------|--------------|--------|
| `prepare` | Before Bluetooth and the stack start. A negative value ends the start. | Caller of `courier_client_start()` |
| `started` | After a start without a failure. It may block. | Caller of `courier_client_start()` |
| `poll` | Each time the stack did its work. It returns the time of the next call. | Courier thread |
| `fatal` | After a fatal error of the kernel or of Courier, before the reset | Any. Write to RAM only. |

Each of them may be NULL. `courier_extension_call()` runs a function in the Courier
thread.

A normal result callback is lost at a restart. `courier_extension_send()` returns
an identifier for the message. Store it. After the restart,
`courier_extension_watch()` gives the message a new callback, or tells that the
message is not in the queue any more. Between the return of
`courier_extension_send()` and the storage of the identifier a loss of power is
possible. The message is then in the queue, and nobody knows it.

### Firmware

`courier/firmware.h` needs `CONFIG_COURIER_FW_UPDATE`. The library receives an
image, verifies the manifest, the blocks and the digest, and decrypts. It calls
functions of the device management for the rest:

| Function | Task |
|----------|------|
| `courier_port_fw_trust` | Keys of the authors, vendor and class |
| `courier_port_fw_image_max` | Size of the place for the image |
| `courier_port_fw_read`, `courier_port_fw_write` | Access to the slots |
| `courier_port_fw_install` | Gives the image to the bootloader and resets the device later |
| `courier_port_fw_restore_previous` | Not called today |

If a function is missing, the link fails. After the trial boot
`courier_fw_state()` returns `COURIER_FW_TRIAL_BOOT`. The device management then
tests the image and calls `courier_fw_trial_result()`.
`courier_fw_sequence_set()` records the number of the image that the manufacturer
installed. All these functions run in the Courier thread. `tests/stack` has a
small implementation.
