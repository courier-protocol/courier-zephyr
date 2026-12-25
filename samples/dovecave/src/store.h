/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STORE_H_
#define STORE_H_

#include <stdint.h>

#include "contract.h"

/* Records of this application in a partition of its own. All functions return 0 or an errno. */

struct dc_ids {
	uint8_t enrolment_id[DC_ID_LEN];
	uint8_t class_id[DC_ID_LEN];
};

struct dc_settings {
	uint64_t config_version;
	uint32_t interval_s;
};

int store_init(void);

/* -ENOENT: the device has no identifiers. */
int store_ids_load(struct dc_ids *ids);
int store_ids_save(const struct dc_ids *ids);

/* Increases the boot counter and returns it. The new value is in the flash before the return. */
int store_next_boot(uint32_t *boot);

/* Without a record: version 0 and the default interval. */
int store_settings_load(struct dc_settings *s);
int store_settings_save(const struct dc_settings *s);

#endif
