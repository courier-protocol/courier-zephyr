/*
 * Courier firmware interface: between the verification of an update and the code that installs it.
 *
 * With CONFIG_COURIER_FW_UPDATE=y the library receives a firmware image, verifies the manifest, the
 * blocks and the digest, and decrypts (spec.md, Appendix A). It has no code for the flash memory and
 * for the bootloader. The device management that selects the option defines the functions
 * courier_port_fw_* of this file and calls the functions courier_fw_*.
 *
 * All functions run in the Courier thread: use courier_extension_call() to get there.
 *
 * Experimental. The protocol and this implementation have no cryptographic review.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef COURIER_FIRMWARE_H_
#define COURIER_FIRMWARE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup courier_firmware Courier firmware interface
 * @{
 */

/** Content of a verified manifest. */
struct courier_fw_manifest {
	uint64_t sequence;
	uint8_t digest[32];
	uint8_t image_digest[32];
	uint32_t image_size;
	uint32_t blob_size;
	uint8_t blob_id[16];
	uint8_t encrypted;
	uint8_t reserved[7];
};

/** Trust anchors of the update. Keep them in the firmware image, not in the storage. */
struct courier_fw_trust {
	uint8_t vendor_id[16];
	uint8_t class_id[16];
	/** Public P-256 keys of the authors, uncompressed SEC1 encoding: 04 || X || Y. */
	uint8_t author_keys[2][65];
	uint8_t author_key_count;
};

/** States of the update as in fw-status (spec.md, Appendix A). */
enum courier_fw_state {
	COURIER_FW_IDLE = 0,
	COURIER_FW_TRIAL_BOOT = 5,
	COURIER_FW_CONFIRMED = 6,
	COURIER_FW_ROLLED_BACK = 7,
	COURIER_FW_REJECTED = 8,
};

/**
 * @name Defined by the device management
 * Each function returns 0 or a negative value if the comment says nothing else.
 * @{
 */

/** Writes the trust anchors. A negative value: the device refuses every update. */
int courier_port_fw_trust(struct courier_fw_trust *out);
/** Size of the place for a new image, 0 if there is none. */
uint32_t courier_port_fw_image_max(void);
/** Slot 0 holds the running image, slot 1 the new image. */
int courier_port_fw_read(uint8_t slot, uint32_t offset, uint8_t *buf, size_t len);
/**
 * Writes to slot 1. Returns after the bytes are durable. offset is a multiple of 256. The library
 * writes blocks of 4 KB, each one complete and from its start, and repeats a block that a loss of
 * power interrupted.
 */
int courier_port_fw_write(uint32_t offset, const uint8_t *data, size_t len);
/** Gives slot 1 to the bootloader if image_ok is 1. Resets some seconds later in both cases. */
void courier_port_fw_install(const struct courier_fw_manifest *manifest, uint8_t image_ok);
/** Goes back from a confirmed image. Not called today: the device refuses such an offer. */
void courier_port_fw_restore_previous(void);

/** @} */

/**
 * @name Defined by Courier
 * @{
 */

/** enum courier_fw_state or a state of the transfer, or a negative errno value. */
int courier_fw_state(void);
/**
 * Reports the test of a new image in the state COURIER_FW_TRIAL_BOOT. Confirm the image to the
 * bootloader before the call with passed = true.
 */
int courier_fw_trial_result(bool passed);
/**
 * Records the sequence number of the running image. The device then refuses offers with this number
 * or a lower one. The number can only grow. An update sets it by itself.
 *
 * @retval -EINVAL  an update is in progress
 */
int courier_fw_sequence_set(uint64_t sequence);

/** @} */

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* COURIER_FIRMWARE_H_ */
