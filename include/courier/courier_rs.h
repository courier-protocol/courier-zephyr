/*
 * Boundary between the Rust library (crates/courier-zephyr of the core) and the C part of the module.
 * Not an application interface. Keep it equal to crates/courier-zephyr/src/{api,port}.rs.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef COURIER_COURIER_RS_H_
#define COURIER_COURIER_RS_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <zephyr/toolchain.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COURIER_RS_ABI_VERSION 2U

/* Return values of the courier_rs_* functions. */
#define COURIER_RS_E_INVALID    (-1)
#define COURIER_RS_E_BUSY       (-2)
#define COURIER_RS_E_STATE      (-3)
#define COURIER_RS_E_STORAGE    (-4)
#define COURIER_RS_E_FULL       (-5)
#define COURIER_RS_E_SIZE       (-6)
#define COURIER_RS_E_NO_BINDING (-7)
#define COURIER_RS_E_EXISTS     (-8)

/* Event kinds of courier_rs_event. */
#define COURIER_RS_EV_TICK                  0
#define COURIER_RS_EV_BOOT                  1
#define COURIER_RS_EV_CONNECTED             2
#define COURIER_RS_EV_NOTIFICATIONS_ENABLED 3
#define COURIER_RS_EV_MTU_CHANGED           4
#define COURIER_RS_EV_FRAME                 5
#define COURIER_RS_EV_DISCONNECTED          6
#define COURIER_RS_EV_CLAIM_ACTION          7

/* Reasons of courier_port_fatal. */
#define COURIER_FATAL_PANIC  1
#define COURIER_FATAL_RANDOM 2

#define COURIER_ADV_SETS_MAX 8

/* Storage area of the application records (courier_core::io::Area::App). */
#define COURIER_AREA_APP 9

struct courier_rs_config {
	uint8_t profile;
	uint8_t blob;
	uint8_t reserved[2];
	uint32_t control_interval_s;
};

struct courier_rs_status {
	uint8_t state;
	uint8_t has_identity;
	uint8_t bindings;
	uint8_t active;
	uint8_t connection_budget;
	uint8_t reserved[3];
	uint32_t eid_counter;
};

struct courier_adv_set {
	uint8_t data[31];
	uint8_t len;
	uint8_t connectable;
	uint8_t reserved[3];
	uint32_t interval_us;
};

struct courier_rs_request {
	uint8_t binding;
	uint8_t code;
	uint8_t reserved[2];
	const uint8_t *options;
	size_t options_len;
	const uint8_t *payload;
	size_t payload_len;
};

struct courier_rs_response {
	uint8_t code;
	uint8_t reserved[3];
	uint8_t *buf;
	size_t cap;
	size_t len;
};

/* --- Exported by the Rust library ---------------------------------------------------------- */

uint32_t courier_rs_abi_version(void);
size_t courier_rs_instance_size(void);
int courier_rs_init(const struct courier_rs_config *config);
int courier_rs_event(uint64_t now_ms, uint8_t kind, uint16_t att_mtu, const uint8_t *data,
		     size_t len);
int courier_rs_next_deadline(uint64_t *out_ms);
ssize_t courier_rs_body_build(uint8_t *out, size_t cap, const uint8_t *path, size_t path_len,
			      int32_t content_format, const uint8_t *payload, size_t payload_len);
ssize_t courier_rs_request_path(const struct courier_rs_request *request, uint8_t *out,
				size_t cap);
int courier_rs_send(uint64_t now_ms, uint8_t binding, uint8_t code, const uint8_t *body,
		    size_t len, uint32_t lifetime_s, uint32_t *id_out);
int courier_rs_identity_create(uint64_t now_ms, const uint8_t *subject, size_t subject_len,
			       uint8_t *claim_code_out);
ssize_t courier_rs_credential(uint8_t *out, size_t cap);
int courier_rs_bind(uint64_t now_ms, const uint8_t *name, size_t name_len, const uint8_t *cred_r,
		    size_t cred_r_len, uint64_t version, uint8_t *binding_out);
int courier_rs_status(struct courier_rs_status *out);
#ifdef CONFIG_COURIER_FW_UPDATE
int courier_rs_fw_trial_result(uint8_t passed);
int courier_rs_fw_set_running(uint64_t sequence);
int courier_rs_fw_state(void);
#endif

/* --- Implemented by the C part of the module ----------------------------------------------- */

int courier_port_random(uint8_t *buf, size_t len);
FUNC_NORETURN void courier_port_fatal(int reason);

/* 0 and *len, 1 if the record does not exist, negative on failure. */
int courier_port_storage_load(uint8_t area, uint32_t id, uint8_t *buf, size_t cap, size_t *len);
/* Returns after the record is durable. Old or new record after a power loss. */
int courier_port_storage_store(uint8_t area, uint32_t id, const uint8_t *data, size_t len);
int courier_port_storage_remove(uint8_t area, uint32_t id);

int courier_port_ble_advertise(const struct courier_adv_set *sets, size_t count);
int courier_port_ble_rotate_address(void);
int courier_port_ble_notify(const uint8_t *frame, size_t len);
int courier_port_ble_disconnect(void);

uint32_t courier_port_app_freshness(const struct courier_rs_request *request);
void courier_port_app_request(const struct courier_rs_request *request,
			      struct courier_rs_response *response);
void courier_port_app_uplink_done(uint32_t id, int status, uint8_t code, const uint8_t *payload,
				  size_t payload_len);
void courier_port_app_binding_event(uint8_t binding, uint8_t event);

#ifdef CONFIG_COURIER_BLOB
int courier_port_app_blob_block(const uint8_t *id, uint32_t offset, const uint8_t *data,
				size_t len);
void courier_port_app_blob_complete(uint8_t binding, const uint8_t *id);
#endif

#ifdef CONFIG_COURIER_FW_UPDATE
struct courier_fw_trust;
struct courier_fw_manifest;
int courier_port_fw_trust(struct courier_fw_trust *out);
/* Size of the place for a new image, 0 if there is none. */
uint32_t courier_port_fw_image_max(void);
/* Slot 0 holds the running image, slot 1 the new image. */
int courier_port_fw_read(uint8_t slot, uint32_t offset, uint8_t *buf, size_t len);
/* Writes to slot 1. Returns after the bytes are durable. offset is a multiple of 256. */
int courier_port_fw_write(uint32_t offset, const uint8_t *data, size_t len);
/* Hands slot 1 to the bootloader if image_ok is 1. Resets a few seconds later in both cases. */
void courier_port_fw_install(const struct courier_fw_manifest *manifest, uint8_t image_ok);
void courier_port_fw_restore_previous(void);
#endif

/* --- Between the C files of the module ----------------------------------------------------- */

/* Called by the Bluetooth port from host callbacks. Copies the data. Never blocks. */
void courier_post_event(uint8_t kind, uint16_t att_mtu, const uint8_t *data, size_t len);
int courier_port_storage_init(void);
int courier_port_ble_init(void);
#ifdef CONFIG_COURIER_FW_UPDATE
/* The new image runs its trial boot and has not reported its self test. */
bool courier_ota_trial_pending(void);
int courier_ota_trial_result(bool passed);
/* Resets when a reset is due. Returns the uptime of the next call, or INT64_MAX. */
int64_t courier_ota_poll(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* COURIER_COURIER_RS_H_ */
