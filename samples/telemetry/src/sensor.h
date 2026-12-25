/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SENSOR_H_
#define SENSOR_H_

#include <stdint.h>

/* Reads the temperature in hundredths of a degree Celsius. Returns 0 or a negative errno. */
int sensor_read(int32_t *centi_celsius);

/* True if the value comes from a generator and not from a sensor. */
extern const _Bool sensor_simulated;

#endif
