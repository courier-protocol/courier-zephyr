/*
 * Shared by courier.c and client.c. Not an application interface.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef COURIER_INTERNAL_H_
#define COURIER_INTERNAL_H_

#include <stddef.h>
#include <stdint.h>

struct courier_send_args {
	uint8_t binding;
	uint8_t code;
	const char *path;
	int32_t format;
	const uint8_t *payload;
	size_t payload_len;
	uint32_t lifetime_s;
	uint32_t *id;
};

/* Runs fn in the Courier thread and returns its result. -EBUSY from a callback. */
int courier_internal_call(int (*fn)(void *arg), void *arg);

/* These two run in the Courier thread. arg: struct courier_send_args, struct courier_status. */
int courier_internal_send(void *arg);
int courier_internal_status(void *arg);

struct courier_message;
struct courier_result;

/* These three exist with CONFIG_COURIER_DIAGNOSTICS=y. */

/* courier_client_send_message() that also returns the identifier. The message needs a callback and
 * its own user_data. The identifier stays valid over a restart.
 */
int courier_internal_send_message(const struct courier_message *message, uint32_t *id);
/* Registers the callback of a message that was queued before the restart. Returns 1, or 0 if the
 * message is not in the queue any more.
 */
int courier_internal_watch(uint32_t id,
			   void (*result)(const struct courier_result *result, void *user_data),
			   void *user_data);
/* Number of messages of the application in the queue, or a negative errno value. */
int courier_internal_queued(void);

/* The Courier thread calls it after it handled its events. Reports a changed state. */
void courier_client_poll(void);

#endif /* COURIER_INTERNAL_H_ */
