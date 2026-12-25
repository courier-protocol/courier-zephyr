/*
 * Hardware of the sample: sensors, LED, reset reason, digest of the image. Written for the
 * Thingy:53. A board without one of the parts works without it.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>

#ifdef CONFIG_BOOTLOADER_MCUBOOT
#include <psa/crypto.h>
#endif

#include "board.h"

LOG_MODULE_REGISTER(board, LOG_LEVEL_INF);

/* --- LED ----------------------------------------------------------------------------------- */

#define BLINK_MS 250

static const struct gpio_dt_spec leds[] = {
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led0), gpios, {0}),
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led1), gpios, {0}),
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led2), gpios, {0}),
};
static atomic_t blinks_left;

/* All colours together are white on an RGB LED. led1 is green on the Thingy:53. */
static void leds_set(bool on)
{
	for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
		if (leds[i].port != NULL && (i == 1 || !IS_ENABLED(CONFIG_DOVECAVE_IDENTIFY_GREEN))) {
			(void)gpio_pin_set_dt(&leds[i], on ? 1 : 0);
		}
	}
}

static void blink_fn(struct k_work *work)
{
	atomic_val_t left = atomic_get(&blinks_left);

	leds_set(left % 2 != 0);
	if (left > 0) {
		atomic_dec(&blinks_left);
		(void)k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(BLINK_MS));
	}
}
static K_WORK_DELAYABLE_DEFINE(blink, blink_fn);

void board_identify(uint32_t seconds)
{
	/* An odd number starts with the LED on. */
	atomic_set(&blinks_left, seconds == 0 ? 0 : (atomic_val_t)(seconds * 1000 / BLINK_MS) - 1);
	(void)k_work_reschedule(&blink, K_NO_WAIT);
}

/* --- Sensors ------------------------------------------------------------------------------- */

#if defined(CONFIG_SENSOR) && DT_HAS_COMPAT_STATUS_OKAY(bosch_bme680)
#define ENVIRONMENT DEVICE_DT_GET(DT_COMPAT_GET_ANY_STATUS_OKAY(bosch_bme680))
#else
#define ENVIRONMENT NULL
#endif
#if defined(CONFIG_SENSOR) && DT_NODE_HAS_COMPAT_STATUS(DT_PATH(vbatt), voltage_divider, okay)
#define BATTERY DEVICE_DT_GET(DT_PATH(vbatt))
#else
#define BATTERY NULL
#endif

static const struct device *const environment = ENVIRONMENT;
static const struct device *const battery = BATTERY;

static bool fetch(const struct device *dev)
{
	int r;

	if (dev == NULL || !device_is_ready(dev)) {
		return false;
	}
	r = sensor_sample_fetch(dev);
	if (r != 0) {
		LOG_WRN("%s: %d", dev->name, r);
	}
	return r == 0;
}

static bool read_channel(const struct device *dev, enum sensor_channel channel, float *out)
{
	struct sensor_value v;

	if (sensor_channel_get(dev, channel, &v) != 0) {
		return false;
	}
	*out = (float)v.val1 + (float)v.val2 / 1000000.0f;
	return true;
}

size_t board_measure(struct dc_value values[BOARD_VALUES_MAX])
{
	static uint32_t generated;
	bool air = fetch(environment), has_temperature;
	float temperature = 0, v;
	size_t n = 0;

	has_temperature = air && read_channel(environment, SENSOR_CHAN_AMBIENT_TEMP, &temperature);
	/* Order of the contract: shorter names first, names of one length by their bytes. */
	if (air && read_channel(environment, SENSOR_CHAN_HUMIDITY, &v)) {
		values[n++] = (struct dc_value){.channel = "humidity", .type = DC_FLOAT, .f = v};
	}
	if (air && read_channel(environment, SENSOR_CHAN_PRESS, &v)) {
		/* Kilopascal to hectopascal. */
		values[n++] = (struct dc_value){.channel = "pressure", .type = DC_FLOAT, .f = v * 10.0f};
	}
	if (!has_temperature) {
		/* Not together with the values of the environment sensor. */
		n = 0;
		values[n++] = (struct dc_value){
			.channel = "uptime_s", .type = DC_INT, .i = k_uptime_get() / MSEC_PER_SEC};
	}
	if (fetch(battery) && read_channel(battery, SENSOR_CHAN_VOLTAGE, &v)) {
		values[n++] = (struct dc_value){
			.channel = "battery_mv", .type = DC_INT, .i = (int64_t)(v * 1000.0f)};
	}
	if (has_temperature) {
		values[n++] = (struct dc_value){
			.channel = "temperature", .type = DC_FLOAT, .f = temperature};
	} else {
		values[n++] = (struct dc_value){
			.channel = "test_value", .type = DC_INT, .i = generated++ % 100};
	}
	return n;
}

/* --- Reset and image ----------------------------------------------------------------------- */

uint32_t board_reset_reason(void)
{
	uint32_t cause;

	if (hwinfo_get_reset_cause(&cause) != 0) {
		return DC_RESET_UNKNOWN;
	}
	(void)hwinfo_clear_reset_cause();
	/* More than one bit can be set. The faults come first. */
	if (cause & RESET_WATCHDOG) {
		return DC_RESET_WATCHDOG;
	}
	if (cause & RESET_CPU_LOCKUP) {
		return DC_RESET_FAULT;
	}
	if (cause & RESET_BROWNOUT) {
		return DC_RESET_BROWNOUT;
	}
	if (cause & RESET_SOFTWARE) {
		return DC_RESET_SOFTWARE;
	}
	if (cause & RESET_PIN) {
		return DC_RESET_PIN;
	}
	/* The register of the nRF53 is zero after power on. */
	return cause == 0 || (cause & RESET_POR) ? DC_RESET_POWER_ON : DC_RESET_UNKNOWN;
}

#ifdef CONFIG_BOOTLOADER_MCUBOOT

#ifndef PARTITION_DEVICE
#define PARTITION_DEVICE FIXED_PARTITION_DEVICE
#define PARTITION_OFFSET FIXED_PARTITION_OFFSET
#define PARTITION_SIZE   FIXED_PARTITION_SIZE
#endif

#define HEADER_MAGIC 0x96f3b83d
#define TLV_MAGIC    0x6907

int board_image_digest(uint8_t digest[DC_DIGEST_LEN])
{
	const struct device *flash = PARTITION_DEVICE(slot0_partition);
	const off_t start = PARTITION_OFFSET(slot0_partition);
	const uint32_t slot = PARTITION_SIZE(slot0_partition);
	psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
	static uint8_t buf[256];
	uint8_t hash[32];
	size_t hash_len;
	uint32_t len;
	int r = flash_read(flash, start, buf, 16);

	if (r != 0) {
		return r;
	}
	if (sys_get_le32(buf) != HEADER_MAGIC || sys_get_le32(&buf[12]) >= slot) {
		return -ENOENT;
	}
	/* Header, code and protected TLVs. */
	len = sys_get_le16(&buf[8]) + sys_get_le16(&buf[10]) + sys_get_le32(&buf[12]);
	if (len > slot - 4) {
		return -ENOENT;
	}
	r = flash_read(flash, start + len, buf, 4);
	if (r != 0) {
		return r;
	}
	if (sys_get_le16(buf) != TLV_MAGIC) {
		return -ENOENT;
	}
	len += sys_get_le16(&buf[2]);
	if (len > slot) {
		return -ENOENT;
	}
	if (psa_crypto_init() != PSA_SUCCESS || psa_hash_setup(&op, PSA_ALG_SHA_256) != PSA_SUCCESS) {
		return -EIO;
	}
	for (uint32_t at = 0; at < len && r == 0; at += sizeof(buf)) {
		size_t n = MIN(sizeof(buf), len - at);

		r = flash_read(flash, start + at, buf, n);
		if (r == 0 && psa_hash_update(&op, buf, n) != PSA_SUCCESS) {
			r = -EIO;
		}
	}
	if (r != 0 || psa_hash_finish(&op, hash, sizeof(hash), &hash_len) != PSA_SUCCESS) {
		(void)psa_hash_abort(&op);
		return r != 0 ? r : -EIO;
	}
	memcpy(digest, hash, DC_DIGEST_LEN);
	return 0;
}

#else

int board_image_digest(uint8_t digest[DC_DIGEST_LEN])
{
	memset(digest, 0, DC_DIGEST_LEN);
	return 0;
}

#endif

void board_init(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
		if (leds[i].port != NULL && gpio_is_ready_dt(&leds[i])) {
			(void)gpio_pin_configure_dt(&leds[i], GPIO_OUTPUT_INACTIVE);
		}
	}
	if (environment != NULL && !device_is_ready(environment)) {
		LOG_WRN("no temperature sensor");
	}
}
