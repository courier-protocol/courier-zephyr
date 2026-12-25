/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BOARD_H_
#define BOARD_H_

#include <stddef.h>
#include <stdint.h>

#include "contract.h"

/* Largest number of values that board_measure() writes. */
#define BOARD_VALUES_MAX 4

void board_init(void);

/*
 * Reads the sensors. Writes the values in the order that the contract requires and returns their
 * number. A sensor that does not answer has no value. Without a temperature
 * the values are "uptime_s" and "test_value", a generated number.
 */
size_t board_measure(struct dc_value values[BOARD_VALUES_MAX]);

/* Blinks the LED for the given time. 0 stops it. Returns at once. */
void board_identify(uint32_t seconds);

/* Reason of the last reset, enum dc_reset. Clears the reason in the hardware. */
uint32_t board_reset_reason(void);

/*
 * First bytes of the SHA-256 of the running image: the signed image with its TLVs in the slot of
 * MCUboot. Zeros without MCUboot.
 */
int board_image_digest(uint8_t digest[DC_DIGEST_LEN]);

#endif
