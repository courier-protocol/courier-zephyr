/*
 * Courier device stack: thread, event queue and application interface.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <courier/courier.h>
#include <courier/courier_rs.h>
#ifdef CONFIG_COURIER_EXTENSION
#include <courier/extension.h>
#endif
#ifdef CONFIG_COURIER_FW_UPDATE
#include <courier/firmware.h>
#endif

#include "internal.h"

LOG_MODULE_REGISTER(courier, CONFIG_COURIER_LOG_LEVEL);

/* Inner options and payload of one message of the application. */
#define BODY_MAX 512

struct event {
	uint8_t kind;
	uint16_t att_mtu;
	uint16_t len;
	uint8_t data[CONFIG_COURIER_ATT_VALUE_MAX];
};

K_MSGQ_DEFINE(events, sizeof(struct event), CONFIG_COURIER_EVENT_QUEUE_SIZE, 4);
/* Wakes the thread: an event, a call of the application, or a changed deadline. */
static K_SEM_DEFINE(wake, 0, 1);
static K_THREAD_STACK_DEFINE(stack, CONFIG_COURIER_THREAD_STACK_SIZE);
static struct k_thread thread;

/*
 * All code of the Rust library runs in the Courier thread. A function of the application
 * interface hands its work to the thread and waits for the result. The stack use of the
 * library therefore depends on one setting, CONFIG_COURIER_THREAD_STACK_SIZE, and not on
 * the threads of the application.
 */
struct call {
	int (*fn)(void *arg);
	void *arg;
	int result;
};
/* One caller at a time. */
static K_MUTEX_DEFINE(call_lock);
static K_SEM_DEFINE(call_done, 0, 1);
static struct call *call_pending;
static struct k_spinlock call_spin;

static const struct courier_callbacks *callbacks;
static void *callbacks_user;
static bool started;
enum { START_NONE, START_RUNNING, START_DONE, START_FAILED };
static atomic_t start_state = ATOMIC_INIT(START_NONE);
/* Longest time that a callback of the Bluetooth host waits for the Courier thread. */
#define QUEUE_WAIT_MS 2000

/* An event did not fit the queue. The thread ends the connection. */
static atomic_t overflow;
/* Buffers of the thread. */
static uint8_t body_buf[BODY_MAX];
static char path_buf[COURIER_PATH_MAX];

static int to_errno(int rs)
{
	switch (rs) {
	case COURIER_RS_E_INVALID:
		return -EINVAL;
	case COURIER_RS_E_BUSY:
		return -EBUSY;
	case COURIER_RS_E_STATE:
		return -EAGAIN;
	case COURIER_RS_E_STORAGE:
		return -EIO;
	case COURIER_RS_E_FULL:
		return -ENOSPC;
	case COURIER_RS_E_SIZE:
		return -EMSGSIZE;
	case COURIER_RS_E_NO_BINDING:
		return -ENOTCONN;
	case COURIER_RS_E_EXISTS:
		return -EALREADY;
	default:
		return rs < 0 ? -EIO : rs;
	}
}

static uint64_t now_ms(void)
{
	return (uint64_t)k_uptime_get();
}

void courier_post_event(uint8_t kind, uint16_t att_mtu, const uint8_t *data, size_t len)
{
	static struct event e;
	static K_MUTEX_DEFINE(scratch);
	bool ok = len <= sizeof(e.data) && !k_is_in_isr();

	if (ok) {
		/* The scratch entry is shared by the callers (Bluetooth RX thread, system work
		 * queue, shell). k_msgq_put copies it.
		 */
		k_mutex_lock(&scratch, K_FOREVER);
		e.kind = kind;
		e.att_mtu = att_mtu;
		e.len = (uint16_t)len;
		if (len > 0) {
			memcpy(e.data, data, len);
		}
		/* A full queue holds the Bluetooth host back, and the link layer of the peer
		 * waits. A unit of a blob has more frames than the queue. The limit is below the
		 * inactivity limit of a session and ends a mutual wait of both threads.
		 */
		ok = k_msgq_put(&events, &e, K_MSEC(QUEUE_WAIT_MS)) == 0;
		k_mutex_unlock(&scratch);
	}
	if (!ok) {
		atomic_set(&overflow, 1);
	}
	k_sem_give(&wake);
}

/* Runs fn in the Courier thread and returns its result. */
int courier_internal_call(int (*fn)(void *arg), void *arg)
{
	struct call c = {.fn = fn, .arg = arg, .result = -EIO};
	k_spinlock_key_t key;

	if (!started) {
		return -EAGAIN;
	}
	if (k_current_get() == &thread) {
		/* A callback called the interface. See courier.h. */
		return -EBUSY;
	}
	if (k_is_in_isr()) {
		return -EWOULDBLOCK;
	}
	k_mutex_lock(&call_lock, K_FOREVER);
	key = k_spin_lock(&call_spin);
	call_pending = &c;
	k_spin_unlock(&call_spin, key);
	k_sem_give(&wake);
	(void)k_sem_take(&call_done, K_FOREVER);
	k_mutex_unlock(&call_lock);
	return c.result;
}

static void run(void *a, void *b, void *c)
{
	static struct event e;
	struct k_sem *ready = a;
	int *result = b;
	struct courier_rs_config config = {
		.profile = IS_ENABLED(CONFIG_COURIER_PROFILE_S) ? 1 : 0,
		.blob = IS_ENABLED(CONFIG_COURIER_BLOB) ? 1 : 0,
		.recovery_after_401_h = CONFIG_COURIER_RECOVERY_AFTER_401_HOURS,
		.adv_interval_idle_us = CONFIG_COURIER_ADV_INTERVAL_IDLE_US,
	};

	ARG_UNUSED(c);

	*result = courier_rs_init(&config);
	if (*result == 0) {
		*result = courier_rs_event(now_ms(), COURIER_RS_EV_BOOT, 0, NULL, 0);
	}
	k_sem_give(ready);
	if (*result != 0) {
		return;
	}

	for (;;) {
		int64_t next = INT64_MAX;
		uint64_t deadline;
		struct call *pending;
		k_spinlock_key_t key;

		if (atomic_cas(&overflow, 1, 0)) {
			LOG_WRN("event queue overflow, the connection ends");
			k_msgq_purge(&events);
			(void)courier_port_ble_disconnect();
			/* The purge can have dropped the end of the connection. The state machine
			 * accepts this event twice.
			 */
			(void)courier_rs_event(now_ms(), COURIER_RS_EV_DISCONNECTED, 0, NULL, 0);
		}
		while (k_msgq_get(&events, &e, K_NO_WAIT) == 0) {
			(void)courier_rs_event(now_ms(), e.kind, e.att_mtu, e.data, e.len);
		}
		key = k_spin_lock(&call_spin);
		pending = call_pending;
		call_pending = NULL;
		k_spin_unlock(&call_spin, key);
		if (pending != NULL) {
			pending->result = pending->fn(pending->arg);
			k_sem_give(&call_done);
		}
		(void)courier_rs_event(now_ms(), COURIER_RS_EV_TICK, 0, NULL, 0);
#ifdef CONFIG_COURIER_CLIENT
		courier_client_poll();
#endif
		if (courier_rs_next_deadline(&deadline) == 1) {
			next = (int64_t)MIN(deadline, (uint64_t)INT64_MAX);
		}
#ifdef CONFIG_COURIER_EXTENSION
		STRUCT_SECTION_FOREACH(courier_extension, x) {
			if (x->poll != NULL) {
				next = MIN(next, x->poll());
			}
		}
#endif
		(void)k_sem_take(&wake, next == INT64_MAX
						? K_FOREVER
						: K_MSEC(MAX(next - k_uptime_get(), 1)));
	}
}

static int start(const struct courier_callbacks *cb, void *user_data);

int courier_start(const struct courier_callbacks *cb, void *user_data)
{
	int r;

	/* One call does the start. A second call at the same time would register the Bluetooth
	 * callbacks twice. A call after a failure of the thread would create the instance again.
	 */
	if (!atomic_cas(&start_state, START_NONE, START_RUNNING)) {
		return atomic_get(&start_state) == START_FAILED ? -EIO : -EALREADY;
	}
	r = start(cb, user_data);
	if (r == 0) {
		atomic_set(&start_state, START_DONE);
	} else if (atomic_get(&start_state) == START_RUNNING) {
		/* Storage or Bluetooth was not ready. Nothing is registered: a later call can
		 * succeed.
		 */
		atomic_set(&start_state, START_NONE);
	}
	return r;
}

static int start(const struct courier_callbacks *cb, void *user_data)
{
	static K_SEM_DEFINE(ready, 0, 1);
	static int result;
	int r;

	if (courier_rs_abi_version() != COURIER_RS_ABI_VERSION) {
		return -ENOTSUP;
	}
	callbacks = cb;
	callbacks_user = user_data;
	r = courier_port_storage_init();
	if (r != 0) {
		LOG_ERR("storage: %d", r);
		return r;
	}
	r = courier_port_ble_init();
	if (r != 0) {
		LOG_ERR("bluetooth: %d", r);
		return r;
	}
	k_thread_create(&thread, stack, K_THREAD_STACK_SIZEOF(stack), run, &ready, &result, NULL,
			CONFIG_COURIER_THREAD_PRIORITY, 0, K_NO_WAIT);
	k_thread_name_set(&thread, "courier");
	(void)k_sem_take(&ready, K_FOREVER);
	if (result != 0) {
		/* The thread has ended. No later call can start it again. */
		atomic_set(&start_state, START_FAILED);
		return to_errno(result);
	}
	started = true;
	LOG_INF("started, static state %u bytes", (unsigned int)courier_rs_instance_size());
	return 0;
}

int courier_internal_send(void *arg)
{
	const struct courier_send_args *a = arg;
	ssize_t n = courier_rs_body_build(body_buf, sizeof(body_buf), (const uint8_t *)a->path,
					  strlen(a->path), a->format, a->payload, a->payload_len);

	if (n < 0) {
		return to_errno((int)n);
	}
	return to_errno(courier_rs_send(now_ms(), a->binding, a->code, body_buf, (size_t)n,
					a->lifetime_s, a->id));
}

int courier_send(uint8_t binding, uint8_t code, const char *path, int32_t format,
		 const uint8_t *payload, size_t payload_len, uint32_t lifetime_s, uint32_t *id)
{
	struct courier_send_args a = {binding, code, path, format, payload, payload_len, lifetime_s, id};

	if (path == NULL || (payload == NULL && payload_len != 0)) {
		return -EINVAL;
	}
	return courier_internal_call(courier_internal_send, &a);
}

int courier_internal_status(void *arg)
{
	struct courier_status *status = arg;
	struct courier_rs_status s;
	int r = courier_rs_status(&s);

	if (r != 0) {
		return to_errno(r);
	}
	status->has_identity = s.has_identity != 0;
	status->bindings = s.bindings;
	status->active = s.active;
	status->state = s.state;
	status->connection_budget = s.connection_budget;
	return 0;
}

int courier_status_get(struct courier_status *status)
{
	return status == NULL ? -EINVAL : courier_internal_call(courier_internal_status, status);
}

struct identity_args {
	const char *subject;
	uint8_t *claim_code;
};

static int do_identity_create(void *arg)
{
	const struct identity_args *a = arg;

	return to_errno(courier_rs_identity_create(now_ms(), (const uint8_t *)a->subject,
						   strlen(a->subject), a->claim_code));
}

int courier_identity_create(const char *subject, uint8_t claim_code[16])
{
	struct identity_args a = {subject, claim_code};

	return subject == NULL ? -EINVAL : courier_internal_call(do_identity_create, &a);
}

struct buf_args {
	uint8_t *out;
	size_t cap;
};

static int do_credential(void *arg)
{
	const struct buf_args *a = arg;
	ssize_t n = courier_rs_credential(a->out, a->cap);

	return n == COURIER_RS_E_STATE ? -ENOENT : to_errno((int)n);
}

int courier_credential_get(uint8_t *out, size_t cap)
{
	struct buf_args a = {out, cap};

	return out == NULL ? -EINVAL : courier_internal_call(do_credential, &a);
}

struct bind_args {
	const char *name;
	const uint8_t *cred_r;
	size_t cred_r_len;
	const uint8_t *reserve;
	size_t reserve_len;
};

static int do_bind(void *arg)
{
	const struct bind_args *a = arg;
	uint8_t binding = 0;
	int r = courier_rs_bind2(now_ms(), (const uint8_t *)a->name, strlen(a->name), a->cred_r,
				 a->cred_r_len, a->reserve, a->reserve_len, 1, &binding);

	return r == 0 ? binding : to_errno(r);
}

int courier_bind(const char *server_name, const uint8_t *cred_r, size_t cred_r_len)
{
	return courier_bind_with_reserve(server_name, cred_r, cred_r_len, NULL, 0);
}

int courier_bind_with_reserve(const char *server_name, const uint8_t *cred_r, size_t cred_r_len,
			      const uint8_t *reserve, size_t reserve_len)
{
	struct bind_args a = {server_name, cred_r, cred_r_len, reserve, reserve_len};

	if (server_name == NULL || cred_r == NULL) {
		return -EINVAL;
	}
	return courier_internal_call(do_bind, &a);
}

struct data_args {
	uint16_t id;
	uint8_t *out;
	const uint8_t *in;
	size_t len;
};

static int do_data_load(void *arg)
{
	const struct data_args *a = arg;
	size_t n = 0;
	int r = courier_port_storage_load(COURIER_AREA_APP, a->id, a->out, a->len, &n);

	if (r == 1) {
		return -ENOENT;
	}
	return r == 0 ? (int)n : r;
}

static int do_data_store(void *arg)
{
	const struct data_args *a = arg;

	return courier_port_storage_store(COURIER_AREA_APP, a->id, a->in, a->len);
}

static int do_data_remove(void *arg)
{
	return courier_port_storage_remove(COURIER_AREA_APP, ((const struct data_args *)arg)->id);
}

/* The records of the application do not touch the Rust library. A callback, which already runs
 * in the Courier thread, may therefore use them directly.
 */
static int data_call(int (*fn)(void *arg), struct data_args *a)
{
	return k_current_get() == &thread ? fn(a) : courier_internal_call(fn, a);
}

int courier_data_load(uint16_t id, uint8_t *out, size_t cap)
{
	struct data_args a = {.id = id, .out = out, .len = cap};

	return out == NULL ? -EINVAL : data_call(do_data_load, &a);
}

int courier_data_store(uint16_t id, const uint8_t *data, size_t len)
{
	struct data_args a = {.id = id, .in = data, .len = len};

	if ((data == NULL && len != 0) || len > COURIER_DATA_MAX) {
		return -EINVAL;
	}
	return data_call(do_data_store, &a);
}

int courier_data_remove(uint16_t id)
{
	struct data_args a = {.id = id};

	return data_call(do_data_remove, &a);
}

int courier_claim_action(void)
{
	if (!started) {
		return -EAGAIN;
	}
	courier_post_event(COURIER_RS_EV_CLAIM_ACTION, 0, NULL, 0);
	return 0;
}

static int do_recovery_after_401(void *arg)
{
	return to_errno(courier_rs_set_recovery_after_401(*(const uint8_t *)arg));
}

int courier_recovery_after_401_set(uint8_t hours)
{
	return courier_internal_call(do_recovery_after_401, &hours);
}

/* --- Extensions ------------------------------------------------------------------------------ */

#ifdef CONFIG_COURIER_EXTENSION
int courier_extension_call(int (*fn)(void *arg), void *arg)
{
	return courier_internal_call(fn, arg);
}

int courier_extension_random(uint8_t *buf, size_t len)
{
	return courier_port_random(buf, len);
}
#endif

#ifdef CONFIG_COURIER_FW_UPDATE
int courier_fw_state(void)
{
	return to_errno(courier_rs_fw_state());
}

int courier_fw_trial_result(bool passed)
{
	return to_errno(courier_rs_fw_trial_result(passed ? 1 : 0));
}

int courier_fw_sequence_set(uint64_t sequence)
{
	return to_errno(courier_rs_fw_set_running(sequence));
}
#endif

/* --- Callbacks of the Rust library. They run in the Courier thread. ------------------------ */

/* Reads an uint option of the inner options. Only Content-Format (12) is needed here. */
static int32_t content_format(const struct courier_rs_request *rq)
{
	size_t pos = 0;
	uint32_t number = 0;

	while (pos < rq->options_len) {
		uint8_t h = rq->options[pos++];
		uint32_t delta = h >> 4;
		uint32_t len = h & 0x0f;

		if (delta == 13 && pos < rq->options_len) {
			delta = rq->options[pos++] + 13U;
		} else if (delta >= 14) {
			return COURIER_FORMAT_NONE;
		}
		if (len == 13 && pos < rq->options_len) {
			len = rq->options[pos++] + 13U;
		} else if (len >= 14) {
			return COURIER_FORMAT_NONE;
		}
		if (pos + len > rq->options_len) {
			return COURIER_FORMAT_NONE;
		}
		number += delta;
		if (number == 12 && len <= 2) {
			int32_t v = 0;

			for (uint32_t i = 0; i < len; i++) {
				v = (v << 8) | rq->options[pos + i];
			}
			return v;
		}
		pos += len;
	}
	return COURIER_FORMAT_NONE;
}

/* Returns false if the path does not fit. The request then gets no callback. */
static bool to_request(const struct courier_rs_request *rq, struct courier_request *out)
{
	ssize_t n = courier_rs_request_path(rq, (uint8_t *)path_buf, sizeof(path_buf) - 1);

	if (n < 0) {
		return false;
	}
	path_buf[n] = '\0';
	out->binding = rq->binding;
	out->code = rq->code;
	out->path = path_buf;
	out->content_format = content_format(rq);
	out->payload = rq->payload;
	out->payload_len = rq->payload_len;
	return true;
}

uint32_t courier_port_app_freshness(const struct courier_rs_request *rq)
{
	struct courier_request request;

	/* The safe default: a request without a declared freshness is treated as an action. */
	if (callbacks == NULL || callbacks->freshness == NULL || !to_request(rq, &request)) {
		return COURIER_FRESH_ACTION_S;
	}
	return callbacks->freshness(&request, callbacks_user);
}

void courier_port_app_request(const struct courier_rs_request *rq, struct courier_rs_response *rs)
{
	struct courier_request request;
	/* Room for the Content-Format option (3 bytes) and the payload marker (1 byte). */
	uint8_t *payload = rs->cap >= 4 ? rs->buf + 4 : NULL;
	struct courier_response response = {
		.code = COURIER_CODE_INTERNAL_ERROR,
		.content_format = COURIER_FORMAT_NONE,
		.payload = payload,
		.payload_cap = payload != NULL ? rs->cap - 4 : 0,
	};
	size_t pos = 0;

	rs->len = 0;
	if (payload == NULL) {
		rs->code = COURIER_CODE_INTERNAL_ERROR;
		return;
	}
	if (callbacks == NULL || callbacks->request == NULL || !to_request(rq, &request)) {
		rs->code = COURIER_CODE_NOT_FOUND;
		return;
	}
	callbacks->request(&request, &response, callbacks_user);
	if (response.payload_len > response.payload_cap || response.content_format > 0xffff) {
		rs->code = COURIER_CODE_INTERNAL_ERROR;
		return;
	}
	rs->code = response.code;
	if (response.content_format >= 0) {
		/* Option 12 with delta 12 and a value of 0, 1 or 2 bytes. */
		uint32_t v = (uint32_t)response.content_format;
		uint8_t n = v == 0 ? 0 : (v < 256 ? 1 : 2);

		rs->buf[pos++] = (uint8_t)(0xc0 | n);
		if (n == 2) {
			rs->buf[pos++] = (uint8_t)(v >> 8);
		}
		if (n >= 1) {
			rs->buf[pos++] = (uint8_t)v;
		}
	}
	if (response.payload_len > 0) {
		rs->buf[pos++] = 0xff;
		memmove(&rs->buf[pos], response.payload, response.payload_len);
		pos += response.payload_len;
	}
	rs->len = pos;
}

void courier_port_app_uplink_done(uint32_t id, int status, uint8_t code, const uint8_t *payload,
				  size_t payload_len)
{
	if (callbacks != NULL && callbacks->uplink_done != NULL) {
		callbacks->uplink_done(id, (enum courier_uplink_status)status, code, payload,
				       payload_len, callbacks_user);
	}
}

void courier_port_app_binding_event(uint8_t binding, uint8_t event)
{
	LOG_INF("binding %u: event %u", binding, event);
	if (callbacks != NULL && callbacks->binding_event != NULL) {
		callbacks->binding_event(binding, (enum courier_binding_event)event,
					 callbacks_user);
	}
}

#ifdef CONFIG_COURIER_BLOB
/* Blobs of the application are not offered by this interface yet. Firmware blobs take the
 * path of courier_port_fw_block.
 */
int courier_port_app_blob_block(const uint8_t *id, uint32_t offset, const uint8_t *data,
				size_t len)
{
	ARG_UNUSED(id);
	ARG_UNUSED(offset);
	ARG_UNUSED(data);
	ARG_UNUSED(len);
	return -ENOTSUP;
}

void courier_port_app_blob_complete(uint8_t binding, const uint8_t *id)
{
	ARG_UNUSED(binding);
	ARG_UNUSED(id);
}
#endif
