/*
 * Courier hello sample: sends "hello <number>" to the server once per minute.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <courier/client.h>

LOG_MODULE_REGISTER(hello, LOG_LEVEL_INF);

/* Runs in the Courier thread. */
static void on_result(const struct courier_result *result, void *user_data)
{
	if (courier_result_ok(result)) {
		LOG_INF("hello %u: received by the server", (unsigned int)(uintptr_t)user_data);
	} else {
		LOG_WRN("hello %u: status %d, code 0x%02x", (unsigned int)(uintptr_t)user_data,
			result->status, result->code);
	}
}

int main(void)
{
	char text[24];
	int r;

	LOG_INF("Courier hello sample. Experimental, no cryptographic review.");
	r = courier_client_start(NULL);

	if (r != 0) {
		LOG_ERR("courier_client_start: %d", r);
		return 0;
	}
	if (courier_client_state() == COURIER_CLIENT_UNPROVISIONED) {
		LOG_INF("No server yet. Run scripts/provision.py, or \"courier provision\" here.");
	}
	courier_client_wait_ready(K_FOREVER);

	for (unsigned int n = 0;; n++) {
		snprintf(text, sizeof(text), "hello %u", n);
		LOG_INF("sending \"%s\"", text);
		r = courier_client_send_text("hello", text, on_result, (void *)(uintptr_t)n);
		if (r != 0) {
			LOG_WRN("not sent: %d", r);
		}
		k_sleep(K_SECONDS(60));
	}
	return 0;
}
