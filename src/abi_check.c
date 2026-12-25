/*
 * Layout of the structures that Rust and C share, as numbers.
 *
 * crates/courier-zephyr/src/abi.rs of the core holds the same table. If one side changes a structure, the
 * build of that side fails until both tables and COURIER_RS_ABI_VERSION are changed.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stddef.h>

#include <zephyr/sys/util.h>
#include <zephyr/toolchain.h>

/* The update structures are declared only with this option. Their layout is checked always. */
#ifndef CONFIG_COURIER_FW_UPDATE
#define CONFIG_COURIER_FW_UPDATE 1
#endif
#include <courier/courier.h>
#include <courier/courier_rs.h>

/* Size of a pointer. */
#define P sizeof(void *)

#define SIZE(type, size)          BUILD_ASSERT(sizeof(struct type) == (size), #type)
#define FIELD(type, field, value) \
	BUILD_ASSERT(offsetof(struct type, field) == (value), #type "." #field)

BUILD_ASSERT(sizeof(size_t) == sizeof(void *) && sizeof(ssize_t) == sizeof(void *));
BUILD_ASSERT(sizeof(int) == 4);

SIZE(courier_rs_config, 8);
FIELD(courier_rs_config, profile, 0);
FIELD(courier_rs_config, blob, 1);
FIELD(courier_rs_config, control_interval_s, 4);

SIZE(courier_rs_status, 12);
FIELD(courier_rs_status, state, 0);
FIELD(courier_rs_status, has_identity, 1);
FIELD(courier_rs_status, bindings, 2);
FIELD(courier_rs_status, active, 3);
FIELD(courier_rs_status, connection_budget, 4);
FIELD(courier_rs_status, eid_counter, 8);

SIZE(courier_adv_set, 40);
FIELD(courier_adv_set, data, 0);
FIELD(courier_adv_set, len, 31);
FIELD(courier_adv_set, connectable, 32);
FIELD(courier_adv_set, interval_us, 36);

SIZE(courier_rs_request, 5 * P);
FIELD(courier_rs_request, binding, 0);
FIELD(courier_rs_request, code, 1);
FIELD(courier_rs_request, options, P);
FIELD(courier_rs_request, options_len, 2 * P);
FIELD(courier_rs_request, payload, 3 * P);
FIELD(courier_rs_request, payload_len, 4 * P);

SIZE(courier_rs_response, 4 * P);
FIELD(courier_rs_response, code, 0);
FIELD(courier_rs_response, buf, P);
FIELD(courier_rs_response, cap, 2 * P);
FIELD(courier_rs_response, len, 3 * P);

SIZE(courier_fw_trust, 163);
FIELD(courier_fw_trust, vendor_id, 0);
FIELD(courier_fw_trust, class_id, 16);
FIELD(courier_fw_trust, author_keys, 32);
FIELD(courier_fw_trust, author_key_count, 162);

SIZE(courier_fw_manifest, 104);
FIELD(courier_fw_manifest, sequence, 0);
FIELD(courier_fw_manifest, digest, 8);
FIELD(courier_fw_manifest, image_digest, 40);
FIELD(courier_fw_manifest, image_size, 72);
FIELD(courier_fw_manifest, blob_size, 76);
FIELD(courier_fw_manifest, blob_id, 80);
FIELD(courier_fw_manifest, encrypted, 96);
