/*
 * Courier client: state, results of messages, resources and the start of a new image.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#ifndef CONFIG_COURIER_CUSTOM_RADIO
#include <zephyr/bluetooth/bluetooth.h>
#endif
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/reboot.h>

#include <courier/client.h>
#include <courier/courier_rs.h>

#include "internal.h"

LOG_MODULE_DECLARE(courier, CONFIG_COURIER_LOG_LEVEL);

/* The queue of the stack has 8 messages. */
#define RESULTS 8
/* Pause before the reset after a failed start. It limits the rate of the restarts. */
#define RESET_DELAY_S 10

static struct courier_client_config config;
static atomic_t state = ATOMIC_INIT(COURIER_CLIENT_STOPPED);
static K_MUTEX_DEFINE(ready_lock);
static K_CONDVAR_DEFINE(ready_cond);

/* Callbacks of the queued messages. Only the Courier thread uses the table. */
static struct {
	bool used;
	uint32_t id;
	courier_result_cb result;
	void *user_data;
} results[RESULTS];

const char *courier_client_state_name(enum courier_client_state s)
{
	switch (s) {
	case COURIER_CLIENT_STOPPED:
		return "stopped";
	case COURIER_CLIENT_UNPROVISIONED:
		return "unprovisioned";
	case COURIER_CLIENT_CONNECTING:
		return "connecting";
	case COURIER_CLIENT_READY:
		return "ready";
	default:
		return "?";
	}
}

enum courier_client_state courier_client_state(void)
{
	return (enum courier_client_state)atomic_get(&state);
}

int courier_client_wait_ready(k_timeout_t timeout)
{
	k_timepoint_t end = sys_timepoint_calc(timeout);
	int r = 0;

	k_mutex_lock(&ready_lock, K_FOREVER);
	while (courier_client_state() != COURIER_CLIENT_READY && r == 0) {
		r = k_condvar_wait(&ready_cond, &ready_lock, sys_timepoint_timeout(end));
	}
	r = courier_client_state() == COURIER_CLIENT_READY ? 0 : -EAGAIN;
	k_mutex_unlock(&ready_lock);
	return r;
}

/* --- Courier thread ------------------------------------------------------------------------ */

static bool attached;

/*
 * Index of the binding that the client uses, or -1. A second binding exists while the device moves
 * to another server (spec.md, Section 8.6). The old one stays in use until it is deleted or until
 * only the new one has keys.
 */
static int binding_of(const struct courier_status *s)
{
	uint8_t usable = (s->bindings & s->active) != 0 ? s->bindings & s->active : s->bindings;

	return usable == 0 ? -1 : (int)find_lsb_set(usable) - 1;
}

void courier_client_poll(void)
{
	struct courier_status status;
	enum courier_client_state now;

	/* An application can use courier.h alone. */
	if (!attached || courier_internal_status(&status) != 0) {
		return;
	}
	if (!status.has_identity || status.bindings == 0) {
		now = COURIER_CLIENT_UNPROVISIONED;
	} else if ((status.active & status.bindings) == 0) {
		now = COURIER_CLIENT_CONNECTING;
	} else {
		now = COURIER_CLIENT_READY;
	}
	if (now == courier_client_state()) {
		return;
	}
	k_mutex_lock(&ready_lock, K_FOREVER);
	atomic_set(&state, now);
	k_condvar_broadcast(&ready_cond);
	k_mutex_unlock(&ready_lock);
	LOG_INF("client %s", courier_client_state_name(now));
	if (config.state_changed != NULL) {
		config.state_changed(now, config.user_data);
	}
	STRUCT_SECTION_FOREACH(courier_state_observer, o) {
		o->state_changed(now, o->user_data);
	}
}

static int attach(void *arg)
{
	ARG_UNUSED(arg);
	attached = true;
	courier_client_poll();
	return 0;
}

static void on_uplink_done(uint32_t id, enum courier_uplink_status status, uint8_t code,
			   const uint8_t *payload, size_t payload_len, void *user_data)
{
	struct courier_result result = {
		.status = status == COURIER_UPLINK_RESPONSE ? 0 : -ETIMEDOUT,
		.code = status == COURIER_UPLINK_RESPONSE ? code : 0,
		.payload = payload,
		.payload_len = payload_len,
	};

	ARG_UNUSED(user_data);
	for (size_t i = 0; i < ARRAY_SIZE(results); i++) {
		if (results[i].used && results[i].id == id) {
			courier_result_cb cb = results[i].result;

			results[i].used = false;
			cb(&result, results[i].user_data);
			return;
		}
	}
	if (result.status != 0) {
		LOG_WRN("message %u: no answer in its lifetime", id);
	} else {
		LOG_DBG("message %u: answer %u.%02u", id, code >> 5, code & 0x1f);
	}
}

/* Returns NULL and the code of the answer if no resource matches. */
static const struct courier_resource *find(const struct courier_request *request, uint8_t *code)
{
	*code = COURIER_CODE_NOT_FOUND;
	STRUCT_SECTION_FOREACH(courier_resource, r) {
		if (strcmp(r->path, request->path) == 0) {
			if (r->method == request->code) {
				return r;
			}
			*code = COURIER_CODE_METHOD_NOT_ALLOWED;
		}
	}
	return NULL;
}

static uint32_t on_freshness(const struct courier_request *request, void *user_data)
{
	uint8_t code;
	const struct courier_resource *r = find(request, &code);

	ARG_UNUSED(user_data);
	/* An unknown request has no effect. It still gets the strict value. */
	return r == NULL ? COURIER_FRESH_ACTION_S : r->freshness_s;
}

static void on_request(const struct courier_request *request, struct courier_response *response,
		       void *user_data)
{
	uint8_t code;
	const struct courier_resource *r = find(request, &code);

	ARG_UNUSED(user_data);
	response->code = r == NULL ? code : r->handler(request, response, r->user_data);
}

static const struct courier_callbacks callbacks = {
	.freshness = on_freshness,
	.request = on_request,
	.uplink_done = on_uplink_done,
};

static int do_send(void *arg)
{
	const struct courier_message *m = arg;
	struct courier_status status;
	uint32_t id;
	struct courier_send_args a = {
		.code = m->method != 0 ? m->method : COURIER_CODE_POST,
		.path = m->path,
		.format = m->format,
		.payload = m->payload,
		.payload_len = m->payload_len,
		.lifetime_s = m->lifetime_s,
		.id = &id,
	};
	size_t slot = 0;
	int r = courier_internal_status(&status);

	if (r != 0) {
		return r;
	}
	r = binding_of(&status);
	if (r < 0) {
		return -ENOTCONN;
	}
	a.binding = (uint8_t)r;

	while (m->result != NULL && slot < ARRAY_SIZE(results) && results[slot].used) {
		slot++;
	}
	if (slot == ARRAY_SIZE(results)) {
		return -ENOSPC;
	}
	r = courier_internal_send(&a);
	if (r == 0 && m->result != NULL) {
		results[slot].used = true;
		results[slot].id = id;
		results[slot].result = m->result;
		results[slot].user_data = m->user_data;
	}
	return r;
}

#ifdef CONFIG_COURIER_DIAGNOSTICS
/* --- Messages over a restart, for the diagnostics ------------------------------------------- */

/* The library has no function for the content of its queue. It stores one record per message: area
 * 6, the place as the number, first the identifier in 4 bytes (little endian). It removes the
 * record when the message leaves the queue. If a later version of the library stores it in another
 * way, a message counts as gone, and tests/diagnostics_reset fails.
 */
#define AREA_UPLINK 6

/* Identifier of the message at a place of the queue, or -1. */
static int64_t queued_id(uint32_t place)
{
	/* Only the Courier thread uses it. */
	static uint8_t record[64];
	size_t len = 0;

	if (courier_port_storage_load(AREA_UPLINK, place, record, sizeof(record), &len) != 0 ||
	    len < sizeof(uint32_t)) {
		return -1;
	}
	return sys_get_le32(record);
}

struct queue_call {
	const struct courier_message *message;
	courier_result_cb result;
	void *user_data;
	uint32_t id;
};

static int do_send_message(void *arg)
{
	struct queue_call *c = arg;
	struct courier_message m = *c->message;
	int r = do_send(&m);

	for (size_t i = 0; r == 0 && i < RESULTS; i++) {
		if (results[i].used && results[i].result == m.result &&
		    results[i].user_data == m.user_data) {
			c->id = results[i].id;
		}
	}
	return r;
}

int courier_internal_send_message(const struct courier_message *message, uint32_t *id)
{
	struct queue_call c = {.message = message};
	int r = courier_internal_call(do_send_message, &c);

	*id = c.id;
	return r;
}

static int do_watch(void *arg)
{
	const struct queue_call *c = arg;
	uint32_t place = 0;
	size_t i = 0;

	while (place < RESULTS && queued_id(place) != c->id) {
		place++;
	}
	while (i < RESULTS && results[i].used) {
		if (results[i].id == c->id) {
			/* The library gives the identifier of a message that left the queue again
			 * after a restart. This is a new message of the application.
			 */
			return 0;
		}
		i++;
	}
	if (place == RESULTS || i == RESULTS) {
		return 0;
	}
	results[i].used = true;
	results[i].id = c->id;
	results[i].result = c->result;
	results[i].user_data = c->user_data;
	return 1;
}

int courier_internal_watch(uint32_t id, courier_result_cb result, void *user_data)
{
	struct queue_call c = {.result = result, .user_data = user_data, .id = id};

	return courier_internal_call(do_watch, &c);
}

static int do_queued(void *arg)
{
	int n = 0;

	ARG_UNUSED(arg);
	for (uint32_t place = 0; place < RESULTS; place++) {
		n += queued_id(place) >= 0 ? 1 : 0;
	}
	return n;
}

int courier_internal_queued(void)
{
	return courier_internal_call(do_queued, NULL);
}
#endif /* CONFIG_COURIER_DIAGNOSTICS */

/* --- Application --------------------------------------------------------------------------- */

int courier_client_send_message(const struct courier_message *message)
{
	struct courier_message copy;

	if (message == NULL || message->path == NULL ||
	    (message->payload == NULL && message->payload_len != 0)) {
		return -EINVAL;
	}
	copy = *message;
	return courier_internal_call(do_send, &copy);
}

int courier_client_send(const char *path, int32_t format, const void *payload, size_t payload_len,
			courier_result_cb result, void *user_data)
{
	return courier_client_send_message(&(struct courier_message){
		.path = path,
		.format = format,
		.payload = payload,
		.payload_len = payload_len,
		.result = result,
		.user_data = user_data,
	});
}

int courier_client_send_text(const char *path, const char *text, courier_result_cb result,
			     void *user_data)
{
	return text == NULL ? -EINVAL
			    : courier_client_send(path, COURIER_FORMAT_TEXT, text, strlen(text),
						  result, user_data);
}

int courier_respond(struct courier_response *response, int32_t format, const void *payload,
		    size_t payload_len)
{
	if (payload_len > response->payload_cap) {
		return -EMSGSIZE;
	}
	if (payload_len > 0) {
		memcpy(response->payload, payload, payload_len);
	}
	response->payload_len = payload_len;
	response->content_format = format;
	return 0;
}

int courier_respond_text(struct courier_response *response, const char *text)
{
	return courier_respond(response, COURIER_FORMAT_TEXT, text, strlen(text));
}

#ifdef CONFIG_COURIER_FW_UPDATE
static struct courier_fw_trust trust;

static int add_key(const char *hex)
{
	size_t len = strlen(hex);

	if (len == 0) {
		return 0;
	}
	if (len != 130 || hex2bin(hex, len, trust.author_keys[trust.author_key_count], 65) != 65) {
		LOG_ERR("an author key has not 130 hex digits");
		return -EINVAL;
	}
	trust.author_key_count++;
	return 0;
}

static int id_from_hex(const char *hex, uint8_t id[16])
{
	return strlen(hex) == 32 && hex2bin(hex, 32, id, 16) == 16 ? 0 : -EINVAL;
}

/* The values are part of the image: MCUboot protects them. */
static int fw_prepare(void)
{
	if (CONFIG_COURIER_FW_AUTHOR_KEY[0] == '\0') {
		LOG_WRN("CONFIG_COURIER_FW_AUTHOR_KEY is empty: the device refuses every update");
		return 0;
	}
	if (id_from_hex(CONFIG_COURIER_FW_VENDOR_ID, trust.vendor_id) != 0 ||
	    id_from_hex(CONFIG_COURIER_FW_CLASS_ID, trust.class_id) != 0) {
		LOG_ERR("CONFIG_COURIER_FW_VENDOR_ID or _CLASS_ID has not 32 hex digits");
		return -EINVAL;
	}
	if (add_key(CONFIG_COURIER_FW_AUTHOR_KEY) != 0 ||
	    add_key(CONFIG_COURIER_FW_AUTHOR_KEY_2) != 0) {
		return -EINVAL;
	}
	courier_fw_trust_set(&trust);
	return 0;
}

static void fw_after_start(void)
{
	bool passed;
	int r;

	if (courier_fw_trial_pending()) {
		passed = config.self_test == NULL || config.self_test(config.user_data);
		r = courier_fw_trial_result(passed);
		LOG_INF("self test of the new image %s (%d)", passed ? "passed" : "failed", r);
	} else if (CONFIG_COURIER_FW_SEQUENCE > 0) {
		/* Fails during an update. The next start repeats it. */
		(void)courier_fw_sequence_set(CONFIG_COURIER_FW_SEQUENCE);
	}
}
#else
static int fw_prepare(void)
{
	return 0;
}

static void fw_after_start(void)
{
}
#endif

static int start(void)
{
	int r = fw_prepare();

	if (r != 0) {
		return r;
	}
#ifndef CONFIG_COURIER_CUSTOM_RADIO
	if (!bt_is_ready()) {
		r = bt_enable(NULL);
		if (r != 0 && r != -EALREADY) {
			LOG_ERR("bt_enable: %d", r);
			return r;
		}
	}
#endif
	r = courier_start(&callbacks, NULL);
	if (r != 0) {
		LOG_ERR("courier_start: %d", r);
		return r;
	}
	return courier_internal_call(attach, NULL);
}

int courier_client_start(const struct courier_client_config *c)
{
	int r;

	if (courier_client_state() != COURIER_CLIENT_STOPPED) {
		return -EALREADY;
	}
	if (c != NULL) {
		config = *c;
	}
	r = start();
	if (r == 0) {
		fw_after_start();
		return 0;
	}
	if (IS_ENABLED(CONFIG_COURIER_CLIENT_RESET_ON_START_FAILURE) && r != -EALREADY) {
		/* A device that does not start can get no repair over the radio. If the image runs
		 * for a trial, MCUboot restores the previous image at the reset.
		 */
		LOG_ERR("start failed: %d, reset in %d s", r, RESET_DELAY_S);
		k_sleep(K_SECONDS(RESET_DELAY_S));
		LOG_PANIC();
		sys_reboot(SYS_REBOOT_COLD);
	}
	return r;
}
