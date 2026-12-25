/*
 * The interface courier/extension.h, in one life of a device between two resets. run.py starts the
 * program again and again with the same flash file and reads the output.
 *
 *   zephyr.exe -flash=<file> -testargs <step>...
 *
 *   refuse         the extension ends the start with -EPERM
 *   start          starts Courier, with an identity and a server
 *   send=<s>       a message with this lifetime. Its identifier goes into the storage
 *   watch          follows the message of an earlier life
 *   call, queued, sleep=<s>
 *   crash=<way>    oops, panic (Rust library) or random (random number generator)
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include <cmdline.h>
#include <posix_board_if.h>

#include <courier/courier_rs.h>
#include <courier/extension.h>

#include "../../../src/internal.h"

#define RECORD 1

/* Public test vector: CRED_R of RFC 9529, Section 3. */
static const uint8_t cred_r[] = {
	0xa2, 0x02, 0x6b, 0x65, 0x78, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x2e, 0x65, 0x64, 0x75, 0x08,
	0xa1, 0x01, 0xa5, 0x01, 0x02, 0x02, 0x41, 0x32, 0x20, 0x01, 0x21, 0x58, 0x20, 0xbb, 0xc3,
	0x49, 0x60, 0x52, 0x6e, 0xa4, 0xd3, 0x2e, 0x94, 0x0c, 0xad, 0x2a, 0x23, 0x41, 0x48, 0xdd,
	0xc2, 0x17, 0x91, 0xa1, 0x2a, 0xfb, 0xcb, 0xac, 0x93, 0x62, 0x20, 0x46, 0xdd, 0x44, 0xf0,
	0x22, 0x58, 0x20, 0x45, 0x19, 0xe2, 0x57, 0x23, 0x6b, 0x2a, 0x0c, 0xe2, 0x02, 0x3f, 0x09,
	0x31, 0xf1, 0xf3, 0x86, 0xca, 0x7a, 0xfd, 0xa6, 0x4f, 0xcd, 0xe0, 0x10, 0x8c, 0x22, 0x4c,
	0x51, 0xea, 0xbf, 0x60, 0x72,
};

/* A radio without a listener. */
int courier_port_ble_init(void)
{
	return 0;
}
int courier_port_ble_advertise(const struct courier_adv_set *sets, size_t count)
{
	ARG_UNUSED(sets);
	ARG_UNUSED(count);
	return 0;
}
int courier_port_ble_rotate_address(void)
{
	return 0;
}
int courier_port_ble_notify(const uint8_t *frame, size_t len)
{
	ARG_UNUSED(frame);
	ARG_UNUSED(len);
	return -ENOTCONN;
}
int courier_port_ble_disconnect(void)
{
	return 0;
}

/* --- Extensions ---------------------------------------------------------------------------- */

static bool refuse;
static atomic_t polls;
static k_tid_t poll_thread;

static int prepare(void)
{
	printk("prepare %d\n", courier_client_state());
	return refuse ? -EPERM : 0;
}

static void started(void)
{
	printk("started %d\n", courier_client_state());
}

/* Wants to run each 10 seconds. */
static int64_t poll(void)
{
	static int64_t next;
	int64_t now = k_uptime_get();

	poll_thread = k_current_get();
	if (now >= next) {
		atomic_inc(&polls);
		next = now + 10 * MSEC_PER_SEC;
	}
	return next;
}

static void fatal(unsigned int reason, const struct arch_esf *esf, int courier_reason)
{
	ARG_UNUSED(esf);
	printk("fatal %u %d\n", reason, courier_reason);
}
COURIER_EXTENSION_DEFINE(ext_all, prepare, started, poll, fatal);
/* Every function is optional. */
COURIER_EXTENSION_DEFINE(ext_empty, NULL, NULL, NULL, NULL);

/* --- Steps --------------------------------------------------------------------------------- */

static int user;

static void on_result(const struct courier_result *result, void *user_data)
{
	printk("result %d %u %d\n", result->status == -ETIMEDOUT, (unsigned int)(k_uptime_get() / 1000),
	       user_data == &user);
}

static int in_thread(void *arg)
{
	uint8_t r[2][16] = {0};

	*(k_tid_t *)arg = k_current_get();
	if (courier_extension_random(r[0], 16) != 0 || courier_extension_random(r[1], 16) != 0) {
		return -EIO;
	}
	return memcmp(r[0], r[1], 16) == 0 ? -EIO : 42;
}

static int start(void)
{
	struct courier_status s;
	int r = courier_client_start(NULL);

	if (r == 0) {
		r = courier_status_get(&s);
	}
	if (r == 0 && !s.has_identity) {
		r = courier_identity_create("extension", NULL);
	}
	if (r == 0 && s.bindings == 0) {
		r = courier_bind("example.edu", cred_r, sizeof(cred_r));
	}
	k_sleep(K_SECONDS(1));
	return r;
}

static int step(const char *name, const char *value)
{
	uint32_t id = 0;
	int r;

	if (strcmp(name, "refuse") == 0) {
		refuse = true;
	} else if (strcmp(name, "start") == 0) {
		return start();
	} else if (strcmp(name, "send") == 0) {
		r = courier_extension_send(&(struct courier_message){
			.path = "value",
			.format = COURIER_FORMAT_TEXT,
			.payload = "1",
			.payload_len = 1,
			.lifetime_s = (uint32_t)atoi(value),
			.result = on_result,
			.user_data = &user,
		}, &id);
		return r != 0 ? r : courier_data_store(RECORD, &id, sizeof(id));
	} else if (strcmp(name, "watch") == 0) {
		if (courier_data_load(RECORD, &id, sizeof(id)) != sizeof(id)) {
			return -ENOENT;
		}
		return courier_extension_watch(id, on_result, &user);
	} else if (strcmp(name, "call") == 0) {
		k_tid_t thread = NULL;

		r = courier_extension_call(in_thread, &thread);
		return thread != NULL && thread != k_current_get() && thread == poll_thread ? r
											    : -EFAULT;
	} else if (strcmp(name, "queued") == 0) {
		return courier_extension_queued();
	} else if (strcmp(name, "polls") == 0) {
		return (int)atomic_get(&polls);
	} else if (strcmp(name, "sleep") == 0) {
		k_sleep(K_SECONDS(atoi(value)));
	} else if (strcmp(name, "crash") == 0) {
		if (strcmp(value, "panic") == 0) {
			courier_port_fatal(COURIER_FATAL_PANIC);
		} else if (strcmp(value, "random") == 0) {
			courier_port_fatal(COURIER_FATAL_RANDOM);
		}
		k_oops();
	} else {
		return -EINVAL;
	}
	return 0;
}

int main(void)
{
	char **argv;
	int argc;

	native_get_test_cmd_line_args(&argc, &argv);
	for (int i = 0; i < argc; i++) {
		char *value = strchr(argv[i], '=');

		if (value != NULL) {
			*value++ = '\0';
		}
		printk("step %s %d\n", argv[i], step(argv[i], value));
	}
	printk("end\n");
	posix_exit(0);
	return 0;
}
