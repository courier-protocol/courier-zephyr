/*
 * Courier telemetry sample: measures the temperature every 10 s and sends one message per
 * minute with all values. Values of the time without a gateway wait in the device.
 *
 *   POST temp    text, one value per line, oldest first: "21.50\n21.75\n..."
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <courier/client.h>

#include "sensor.h"

LOG_MODULE_REGISTER(telemetry, LOG_LEVEL_INF);

#define MEASURE_S   10
#define PER_MESSAGE 6
/* Values that wait for a free place in the queue. The oldest value goes first. */
#define VALUES_MAX  60

static int32_t values[VALUES_MAX];
static size_t count;

static void on_result(const struct courier_result *result, void *user_data)
{
	ARG_UNUSED(user_data);
	if (courier_result_ok(result)) {
		LOG_INF("values stored by the server");
	} else {
		LOG_WRN("values lost: status %d, code 0x%02x", result->status, result->code);
	}
}

static void measure(void)
{
	int32_t v;
	int r = sensor_read(&v);

	if (r != 0) {
		LOG_WRN("sensor: %d", r);
		return;
	}
	if (count == VALUES_MAX) {
		memmove(values, values + 1, sizeof(values[0]) * --count);
	}
	values[count++] = v;
}

/* Returns the errno value of the client. The values stay if the message was not queued. */
static int send_values(void)
{
	char text[PER_MESSAGE * 10];
	size_t n = MIN(count, PER_MESSAGE), len = 0;
	int r;

	for (size_t i = 0; i < n; i++) {
		int32_t v = values[i];

		len += (size_t)snprintf(text + len, sizeof(text) - len, "%s%s%d.%02d",
					i > 0 ? "\n" : "", v < 0 ? "-" : "", abs(v) / 100,
					abs(v) % 100);
	}
	/* A value older than a day has no use: it leaves the queue. */
	r = courier_client_send_message(&(struct courier_message){
		.path = "temp",
		.format = COURIER_FORMAT_TEXT,
		.payload = text,
		.payload_len = len,
		.lifetime_s = 24 * 3600,
		.result = on_result,
	});
	if (r == 0) {
		count -= n;
		memmove(values, values + n, sizeof(values[0]) * count);
		LOG_INF("%u values queued", (unsigned int)n);
	}
	return r;
}

int main(void)
{
	int r;

	LOG_INF("Courier telemetry sample, %s.",
		sensor_simulated ? "simulated sensor" : "chip temperature");
	r = courier_client_start(NULL);

	if (r != 0) {
		LOG_ERR("courier_client_start: %d", r);
		return 0;
	}
	for (;;) {
		measure();
		while (count >= PER_MESSAGE) {
			r = send_values();
			if (r != 0) {
				/* -ENOTCONN: no server yet. -ENOSPC: 8 messages wait already. */
				LOG_INF("%u values wait (%d)", (unsigned int)count, r);
				break;
			}
		}
		k_sleep(K_SECONDS(MEASURE_S));
	}
	return 0;
}
