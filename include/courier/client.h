/*
 * Courier client: the interface for most applications.
 *
 * Experimental. The protocol and this implementation have no cryptographic review.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef COURIER_CLIENT_H_
#define COURIER_CLIENT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/iterable_sections.h>
#include <zephyr/sys/util.h>

#include <courier/courier.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup courier_client Courier client
 *
 * The client connects a device with one server. It starts Bluetooth and the Courier stack,
 * reports the state, sends messages and passes requests of the server to the resources of the
 * application.
 *
 * Threads. The functions may be called from every thread except the system work queue, but not
 * from an interrupt handler. They can block for some seconds during the key exchange.
 *
 * Callbacks. All callbacks, except courier_client_config.self_test, run in the thread of the
 * stack and use its stack memory. A callback returns within a few milliseconds. In a callback
 * the functions that send return -EBUSY: give a semaphore or submit work to a work queue of the
 * application instead. courier_client_state(), courier_respond() and courier_data_*() are
 * allowed.
 * @{
 */

/** State of the client. */
enum courier_client_state {
	/** courier_client_start() did not run or failed. */
	COURIER_CLIENT_STOPPED,
	/** The device has no identity or no server. See docs/provisioning.md. */
	COURIER_CLIENT_UNPROVISIONED,
	/** The device has a server. The key exchange waits for a gateway. */
	COURIER_CLIENT_CONNECTING,
	/**
	 * The device and the server have common keys. The state stays READY without a gateway in
	 * range: messages wait in the device until a gateway comes.
	 */
	COURIER_CLIENT_READY,
};

/** Called for every change of the state, the first time during courier_client_start(). */
typedef void (*courier_state_cb)(enum courier_client_state state, void *user_data);

/** Name of a state for log messages, for example "ready". */
const char *courier_client_state_name(enum courier_client_state state);

/** Configuration of the client. Every member may be zero. */
struct courier_client_config {
	courier_state_cb state_changed;
	void *user_data;
#if defined(CONFIG_COURIER_FW_UPDATE) || defined(__DOXYGEN__)
	/**
	 * Test of a new firmware image in its first boot. Return true to keep the image. With
	 * false the device resets and the bootloader restores the previous image.
	 *
	 * The function runs in the thread that called courier_client_start(), after the stack
	 * started, and may take CONFIG_COURIER_FW_TRIAL_TIMEOUT_S seconds. Test the functions
	 * without which the device cannot get another update or cannot do its work.
	 * Without a function the image passes as soon as Bluetooth and the stack run.
	 */
	bool (*self_test)(void *user_data);
#endif
};

/**
 * Starts Bluetooth, if the application did not do it, and the Courier stack. Call it once.
 *
 * With CONFIG_COURIER_CLIENT_RESET_ON_START_FAILURE the device resets 10 s after a failure, and
 * the function does not return. Without the option it returns a negative errno value.
 *
 * @param config  May be NULL. The content is copied.
 */
int courier_client_start(const struct courier_client_config *config);

/** Current state. It may be called from every context. */
enum courier_client_state courier_client_state(void);

/**
 * Waits until the client is ready.
 * @retval -EAGAIN  the time is over
 */
int courier_client_wait_ready(k_timeout_t timeout);

/**
 * @name Messages to the server
 * @{
 */

/** Result of a message. The pointers are valid until the callback returns. */
struct courier_result {
	/** 0: the server answered. -ETIMEDOUT: no answer in the lifetime of the message. */
	int status;
	/** CoAP response code of the server, 0 without an answer. */
	uint8_t code;
	const uint8_t *payload;
	size_t payload_len;
};

/** True if the server answered with a success code (2.xx). */
static inline bool courier_result_ok(const struct courier_result *result)
{
	return result->status == 0 && (result->code >> 5) == 2;
}

typedef void (*courier_result_cb)(const struct courier_result *result, void *user_data);

/** A message with all options. */
struct courier_message {
	/** Uri-Path, segments joined with '/', for example "telemetry/temp". */
	const char *path;
	/** COURIER_FORMAT_TEXT, COURIER_FORMAT_CBOR or another Content-Format. */
	int32_t format;
	const void *payload;
	size_t payload_len;
	/** CoAP method. 0 selects COURIER_CODE_POST. */
	uint8_t method;
	/** Seconds until the message expires. 0 selects 72 h, which is the limit. */
	uint32_t lifetime_s;
	/** May be NULL. */
	courier_result_cb result;
	void *user_data;
};

/**
 * Queues a message for the server. When the function returns 0, the message is in non-volatile
 * memory. It survives a restart and leaves the device with the next gateway.
 *
 * The callback is not stored: after a restart the result of an older message is only a line in
 * the log.
 *
 * @retval -ENOTCONN  the device has no server
 * @retval -ENOSPC    the queue is full: 8 messages wait
 * @retval -EMSGSIZE  path and payload have more than about 500 bytes together
 * @retval -EBUSY     called from a callback
 * @retval -EAGAIN    the client is not started
 */
int courier_client_send_message(const struct courier_message *message);

/** Queues a POST with the default lifetime. Return values: courier_client_send_message(). */
int courier_client_send(const char *path, int32_t format, const void *payload, size_t payload_len,
			courier_result_cb result, void *user_data);

/** Queues a POST with a text. Return values: courier_client_send_message(). */
int courier_client_send_text(const char *path, const char *text, courier_result_cb result,
			     void *user_data);

/** @} */

/**
 * @name Requests of the server
 *
 * The server can send requests only after the first message of the device: that message
 * completes the key exchange on its side. An application without messages of its own sends one
 * after the first READY.
 * @{
 */

/**
 * Executes a request. The client calls it at most once per request, also across a loss of power.
 *
 * @param response  Payload of the answer. Fill it with courier_respond() or courier_respond_text().
 *                  Without a call the answer has no payload.
 * @return CoAP response code, for example COURIER_CODE_CHANGED.
 */
typedef uint8_t (*courier_resource_handler)(const struct courier_request *request,
					    struct courier_response *response, void *user_data);

/** Writes the payload of a response. @retval -EMSGSIZE the payload does not fit */
int courier_respond(struct courier_response *response, int32_t format, const void *payload,
		    size_t payload_len);

/** Writes a text as the payload of a response. @retval -EMSGSIZE the text does not fit */
int courier_respond_text(struct courier_response *response, const char *text);

/** One method of one path. Use COURIER_RESOURCE_DEFINE. */
struct courier_resource {
	const char *path;
	courier_resource_handler handler;
	void *user_data;
	uint32_t freshness_s;
	uint8_t method;
};

/**
 * Registers a handler at build time, in any source file or library of the application.
 *
 * @param _name       Name of the C object.
 * @param _path       Uri-Path without a leading '/', for example "led" or "config/interval".
 * @param _method     COURIER_CODE_GET, _POST, _PUT or _DELETE. One definition per method.
 * @param _freshness  Largest age of the request:
 *                    COURIER_FRESH_ACTION_S (30 s) if it does something, for example opens a lock,
 *                    COURIER_FRESH_STATE_S (1 day) if it sets a value that a later one corrects,
 *                    0 only for a GET without a side effect. An attacker can delay requests, and
 *                    this value limits the delay.
 * @param _handler    courier_resource_handler
 * @param _user_data  Passed to the handler.
 *
 * The client answers an unknown path with 4.04 and an unknown method with 4.05.
 */
#define COURIER_RESOURCE_DEFINE(_name, _path, _method, _freshness, _handler, _user_data)           \
	BUILD_ASSERT((_freshness) != 0 || (_method) == COURIER_CODE_GET,                           \
		     "only a GET may have the freshness 0");                                       \
	BUILD_ASSERT(sizeof(_path) <= COURIER_PATH_MAX, "the path is too long");                   \
	static const STRUCT_SECTION_ITERABLE(courier_resource, _name) = {                          \
		.path = (_path),                                                                   \
		.handler = (_handler),                                                             \
		.user_data = (_user_data),                                                         \
		.freshness_s = (_freshness),                                                       \
		.method = (_method),                                                               \
	}

/** @} */

/** One observer of the state. Use COURIER_STATE_OBSERVER_DEFINE. */
struct courier_state_observer {
	courier_state_cb state_changed;
	void *user_data;
};

/**
 * Registers a further callback for the state at build time. A library that adds a service on top
 * of Courier uses it together with COURIER_RESOURCE_DEFINE. See docs/extending.md.
 */
#define COURIER_STATE_OBSERVER_DEFINE(_name, _state_changed, _user_data)                           \
	static const STRUCT_SECTION_ITERABLE(courier_state_observer, _name) = {                    \
		.state_changed = (_state_changed),                                                 \
		.user_data = (_user_data),                                                         \
	}

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* COURIER_CLIENT_H_ */
