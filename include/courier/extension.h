/*
 * Courier extensions: the interface for a library that builds on Courier.
 *
 * An application needs courier/client.h only. A device management adds what needs more: work in
 * the Courier thread, a message that it follows over a restart, a record of a crash.
 * docs/extending.md describes the use.
 *
 * Experimental. The protocol and this implementation have no cryptographic review.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef COURIER_EXTENSION_H_
#define COURIER_EXTENSION_H_

#include <stddef.h>
#include <stdint.h>

#include <zephyr/arch/exception.h>
#include <zephyr/sys/iterable_sections.h>

#include <courier/client.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup courier_extension Courier extensions
 *
 * Needs CONFIG_COURIER_EXTENSION=y. A library selects the option.
 * @{
 */

/** Functions of an extension. Each one may be NULL. */
struct courier_extension {
	/**
	 * Runs in courier_client_start(), before Bluetooth and the stack start. A negative errno value
	 * ends the start.
	 */
	int (*prepare)(void);
	/** Runs at the end of courier_client_start(), after a start without a failure. It may block. */
	void (*started)(void);
	/**
	 * Runs in the Courier thread each time the thread did its work, from the start on. Returns the
	 * uptime in milliseconds at which it wants to run again, or INT64_MAX.
	 */
	int64_t (*poll)(void);
	/**
	 * Runs in the fatal error handler, before the last log messages and before the reset. The
	 * kernel can be in any state. Use no function of the kernel and write to RAM only.
	 *
	 * @param reason          reason of k_sys_fatal_error_handler()
	 * @param esf             registers, or NULL
	 * @param courier_reason  COURIER_EXTENSION_PANIC or _RANDOM if Courier ended the firmware, or 0
	 *
	 * With CONFIG_COURIER_RESET_ON_FATAL_ERROR=n the application has its own handler. This function
	 * then runs only for an error of Courier.
	 */
	void (*fatal)(unsigned int reason, const struct arch_esf *esf, int courier_reason);
};

/** Values of courier_reason. */
#define COURIER_EXTENSION_PANIC  1
#define COURIER_EXTENSION_RANDOM 2

/** Registers an extension at build time. */
#define COURIER_EXTENSION_DEFINE(_name, _prepare, _started, _poll, _fatal)                         \
	static const STRUCT_SECTION_ITERABLE(courier_extension, _name) = {                         \
		.prepare = (_prepare),                                                             \
		.started = (_started),                                                             \
		.poll = (_poll),                                                                   \
		.fatal = (_fatal),                                                                 \
	}

/**
 * Runs a function in the Courier thread and returns its result.
 *
 * @retval -EBUSY   called from a callback of Courier
 * @retval -EAGAIN  the stack is not started
 */
int courier_extension_call(int (*fn)(void *arg), void *arg);

/** Random bytes from the generator that Courier uses for its keys. 0 or a negative value. */
int courier_extension_random(uint8_t *buf, size_t len);

/**
 * @name Messages over a restart
 * @{
 */

/** Places in the queue of messages. All parts of the firmware share them. */
#define COURIER_EXTENSION_QUEUE_PLACES 8

/**
 * courier_client_send_message() that also returns the identifier of the message. The message needs a
 * callback and a user_data that no other waiting message has. The identifier stays valid over a
 * restart. Store it to follow the message with courier_extension_watch().
 */
int courier_extension_send(const struct courier_message *message, uint32_t *id);

/**
 * Registers the callback of a message that was queued before the restart.
 *
 * @return 1, or 0 if the message is not in the queue any more: the server answered, or it expired
 */
int courier_extension_watch(uint32_t id, courier_result_cb result, void *user_data);

/** Number of messages in the queue, or a negative errno value. */
int courier_extension_queued(void);

/** @} */

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* COURIER_EXTENSION_H_ */
