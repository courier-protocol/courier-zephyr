/* SPDX-License-Identifier: Apache-2.0 */
#ifndef APP_H_
#define APP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "store.h"

/* Functions for the shell. */

struct app_status {
	bool has_ids;
	bool accepted;
	uint32_t boot;
	uint64_t config_version;
	uint32_t interval_s;
	size_t records;
	/* CoAP code of the last answer to hello, 0 without an answer. */
	uint8_t hello_code;
};

void app_status_get(struct app_status *out);
/* Stores the identifiers and sends hello again. */
int app_ids_set(const struct dc_ids *ids);
void app_hello_request(void);

#endif
