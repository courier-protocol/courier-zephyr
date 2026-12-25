/*
 * Courier command sample: the server sends requests to the device.
 *
 *   POST identify   command: LED on for the given seconds, "1" to "300"
 *   GET  interval   reads a setting
 *   PUT  interval   changes the setting, "10" to "86400". It survives a restart.
 *
 * The device reports its setting after each start (POST interval). The server can send requests
 * only after the first message of a device.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <stdio.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

#include <courier/client.h>

LOG_MODULE_REGISTER(command, LOG_LEVEL_INF);

/* Record of the application: 4 bytes, big endian. */
#define DATA_INTERVAL 1

static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET_OR(DT_ALIAS(led0), gpios, {0});
static uint32_t interval_s = 900;

/* Decimal number of at most 6 digits. The payload is no C string. */
static int parse_number(const struct courier_request *request, uint32_t min, uint32_t max,
			uint32_t *out)
{
	uint32_t v = 0;

	if (request->payload_len == 0 || request->payload_len > 6) {
		return -EINVAL;
	}
	for (size_t i = 0; i < request->payload_len; i++) {
		if (request->payload[i] < '0' || request->payload[i] > '9') {
			return -EINVAL;
		}
		v = v * 10U + (request->payload[i] - '0');
	}
	*out = v;
	return v < min || v > max ? -ERANGE : 0;
}

static void led_set(bool on)
{
	if (led.port != NULL) {
		(void)gpio_pin_set_dt(&led, on ? 1 : 0);
	}
	LOG_INF("led %s", on ? "on" : "off");
}

static void led_off_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	led_set(false);
}
static K_WORK_DELAYABLE_DEFINE(led_off, led_off_fn);

/* The handlers run in the Courier thread and return at once. Longer work goes to a work item. */
static uint8_t identify(const struct courier_request *request, struct courier_response *response,
			void *user_data)
{
	uint32_t seconds;

	ARG_UNUSED(response);
	ARG_UNUSED(user_data);
	if (parse_number(request, 1, 300, &seconds) != 0) {
		return COURIER_CODE_BAD_REQUEST;
	}
	LOG_INF("identify for %u s", seconds);
	led_set(true);
	(void)k_work_reschedule(&led_off, K_SECONDS(seconds));
	return COURIER_CODE_CHANGED;
}
/* The LED must not go on because of a request that somebody held back for hours. */
COURIER_RESOURCE_DEFINE(res_identify, "identify", COURIER_CODE_POST, COURIER_FRESH_ACTION_S,
			identify, NULL);

static uint8_t get_interval(const struct courier_request *request,
			    struct courier_response *response, void *user_data)
{
	char text[12];

	ARG_UNUSED(request);
	ARG_UNUSED(user_data);
	snprintf(text, sizeof(text), "%u", interval_s);
	return courier_respond_text(response, text) == 0 ? COURIER_CODE_CONTENT
							 : COURIER_CODE_INTERNAL_ERROR;
}
COURIER_RESOURCE_DEFINE(res_get_interval, "interval", COURIER_CODE_GET, 0, get_interval, NULL);

static uint8_t put_interval(const struct courier_request *request,
			    struct courier_response *response, void *user_data)
{
	uint8_t record[4];
	uint32_t v;

	ARG_UNUSED(response);
	ARG_UNUSED(user_data);
	if (parse_number(request, 10, 86400, &v) != 0) {
		return COURIER_CODE_BAD_REQUEST;
	}
	/* Stored before the server gets the confirmation. */
	sys_put_be32(v, record);
	if (courier_data_store(DATA_INTERVAL, record, sizeof(record)) != 0) {
		return COURIER_CODE_INTERNAL_ERROR;
	}
	interval_s = v;
	LOG_INF("interval %u s", v);
	return COURIER_CODE_CHANGED;
}
COURIER_RESOURCE_DEFINE(res_put_interval, "interval", COURIER_CODE_PUT, COURIER_FRESH_STATE_S,
			put_interval, NULL);

int main(void)
{
	uint8_t record[4];
	char text[12];
	int r;

	LOG_INF("Courier command sample. Experimental, no cryptographic review.");
	if (led.port != NULL && gpio_is_ready_dt(&led)) {
		(void)gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
	}
	r = courier_client_start(NULL);
	if (r != 0) {
		LOG_ERR("courier_client_start: %d", r);
		return 0;
	}
	if (courier_data_load(DATA_INTERVAL, record, sizeof(record)) == sizeof(record)) {
		interval_s = sys_get_be32(record);
	}
	LOG_INF("interval %u s", interval_s);

	courier_client_wait_ready(K_FOREVER);
	snprintf(text, sizeof(text), "%u", interval_s);
	r = courier_client_send_text("interval", text, NULL, NULL);
	if (r != 0) {
		LOG_WRN("not sent: %d", r);
	}
	return 0;
}
