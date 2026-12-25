# Extending: a service layer

The SDK transports messages. It defines no telemetry format, no configuration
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
  use, and document the range. The diagnostics use 4080 to 4090
  (`CONFIG_COURIER_DIAGNOSTICS_DATA_ID`) and the path `diag`.
- Use a work queue of your own. The system work queue must not wait for the
  Courier thread.
- If the library is a static library without a referenced symbol, link it with
  `zephyr_library()`: Zephyr then keeps its definitions.
