/*
 * Sensor value of the sample: the temperature of the chip where Zephyr has a driver for it
 * (nRF54L15), otherwise a generated value.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>

#include "sensor.h"

#if DT_NODE_HAS_COMPAT_STATUS(DT_NODELABEL(temp), nordic_nrf_temp, okay)

const _Bool sensor_simulated;

int sensor_read(int32_t *centi_celsius)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(temp));
	struct sensor_value v;
	int r;

	if (!device_is_ready(dev)) {
		return -ENODEV;
	}
	r = sensor_sample_fetch(dev);
	if (r == 0) {
		r = sensor_channel_get(dev, SENSOR_CHAN_DIE_TEMP, &v);
	}
	if (r == 0) {
		*centi_celsius = v.val1 * 100 + v.val2 / 10000;
	}
	return r;
}

#else

const _Bool sensor_simulated = 1;

/* 20.00 to 24.75 degrees in steps of 0.25. */
int sensor_read(int32_t *centi_celsius)
{
	static uint32_t n;

	*centi_celsius = 2000 + (int32_t)(n % 20U) * 25;
	n++;
	return 0;
}

#endif
