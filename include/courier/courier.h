/*
 * Courier device stack: complete application interface.
 *
 * Most applications need only client.h, which is built on this interface.
 * Section numbers with "spec.md" refer to the protocol specification in the courier repository.
 *
 * Experimental. The protocol and this implementation have no cryptographic review.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef COURIER_COURIER_H_
#define COURIER_COURIER_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup courier Courier device stack
 *
 * Threads. The stack has one thread. All protocol code, the cryptography and the storage
 * writes run in it. Every function of this interface may be called from any other thread,
 * but not from an interrupt handler. A function hands its work to the thread of the stack
 * and waits for the result. It can block while the stack handles an event, in the worst
 * case for one EDHOC step (about 1 s on a Cortex-M33 without acceleration, not measured).
 *
 * Callbacks. All callbacks run in the thread of the stack. A callback must return within
 * a few milliseconds. A callback must not call a function of this interface, except the
 * courier_data_* functions. Another call returns -EBUSY and has no effect. Submit a work item
 * instead. Do not call this interface from the system work queue or from a callback of the
 * Bluetooth host: the call waits for the thread of the stack, which can wait for the host.
 *
 * Memory. The stack uses no heap. Its state is static. A pointer that the stack passes
 * to a callback is valid until the callback returns. A pointer that the application passes
 * to a function is used only during the call.
 *
 * Return values. 0 or a positive value on success, a negative errno value on failure.
 * @{
 */

/** CoAP codes that an application needs (RFC 7252). */
#define COURIER_CODE_GET     0x01
#define COURIER_CODE_POST    0x02
#define COURIER_CODE_PUT     0x03
#define COURIER_CODE_DELETE  0x04
#define COURIER_CODE_CREATED 0x41
#define COURIER_CODE_DELETED 0x42
#define COURIER_CODE_CHANGED 0x44
#define COURIER_CODE_CONTENT 0x45
#define COURIER_CODE_BAD_REQUEST 0x80
#define COURIER_CODE_NOT_FOUND   0x84
#define COURIER_CODE_METHOD_NOT_ALLOWED 0x85
#define COURIER_CODE_INTERNAL_ERROR 0xa0

/** No Content-Format option. */
#define COURIER_FORMAT_NONE (-1)
#define COURIER_FORMAT_TEXT 0
#define COURIER_FORMAT_OCTETS 42
#define COURIER_FORMAT_CBOR 60

/** Largest Uri-Path as text that the stack passes to a callback, with the terminator. */
#define COURIER_PATH_MAX 64
/** Largest CRED_I in bytes. */
#define COURIER_CRED_MAX 190
/** Echo lifetime for a request with a physical effect (spec.md, Section 5.5). */
#define COURIER_FRESH_ACTION_S 30
/** Echo lifetime for a request that changes correctable state. */
#define COURIER_FRESH_STATE_S 86400

/** A request of the server. */
struct courier_request {
	/** Index of the binding, 0 or 1. */
	uint8_t binding;
	/** CoAP method code. */
	uint8_t code;
	/** Uri-Path, segments joined with '/', without a leading '/'. Never NULL. */
	const char *path;
	/** Content-Format, or COURIER_FORMAT_NONE. */
	int32_t content_format;
	const uint8_t *payload;
	size_t payload_len;
};

/** The response of the application. The stack sets code 5.00 and length 0 before the call. */
struct courier_response {
	/** CoAP response code. */
	uint8_t code;
	/** Content-Format, or COURIER_FORMAT_NONE. */
	int32_t content_format;
	/** Buffer for the payload. */
	uint8_t *payload;
	size_t payload_cap;
	/** Bytes that the application wrote, at most payload_cap. */
	size_t payload_len;
};

/** Result of an uplink. */
enum courier_uplink_status {
	/** The device verified the OSCORE response of the server. */
	COURIER_UPLINK_RESPONSE = 0,
	/** The lifetime ended. The server may or may not have received the message. */
	COURIER_UPLINK_EXPIRED = 1,
};

enum courier_binding_event {
	/** The server or a claim created the binding. Not reported for courier_bind. */
	COURIER_BINDING_CREATED = 0,
	/** The handshake is complete. Messages are exchanged from now on. */
	COURIER_BINDING_ACTIVE = 1,
	COURIER_BINDING_DELETED = 2,
};

/** Callbacks of the application. Every member may be NULL. */
struct courier_callbacks {
	/**
	 * States the freshness that a request needs, before the stack executes it.
	 * Return 0 for a read without side effect, otherwise the Echo lifetime in seconds:
	 * COURIER_FRESH_ACTION_S or COURIER_FRESH_STATE_S. The stack then executes only a
	 * request that the server sent after a challenge of this device.
	 * Without this callback every request needs COURIER_FRESH_ACTION_S.
	 */
	uint32_t (*freshness)(const struct courier_request *request, void *user_data);
	/**
	 * Executes a verified request. The stack calls it at most once per request, also
	 * across a power loss. Without this callback every request gets 4.04.
	 */
	void (*request)(const struct courier_request *request,
			struct courier_response *response, void *user_data);
	/**
	 * Reports the end of an uplink. After a power loss a response can be reported twice.
	 */
	void (*uplink_done)(uint32_t id, enum courier_uplink_status status, uint8_t code,
			    const uint8_t *payload, size_t payload_len, void *user_data);
	void (*binding_event)(uint8_t binding, enum courier_binding_event event, void *user_data);
};

/**
 * Starts the stack: mounts the storage, registers the GATT service, starts the thread and
 * restores the state. Call it once, after bt_enable(). A device with an identity and a
 * binding starts to advertise.
 *
 * Returns -EALREADY for a second call, also while the first call runs. If the storage or the
 * Bluetooth host is not ready, the call fails and a later call can succeed. If the restore of
 * the state fails, every later call returns -EIO: reset the device.
 */
int courier_start(const struct courier_callbacks *callbacks, void *user_data);

/**
 * Queues a message for the server of a binding. The message is in non-volatile storage when
 * the function returns. The stack delivers it through the next gateway and reports the
 * result with uplink_done.
 *
 * @param binding     Index of the binding.
 * @param code        CoAP method, for example COURIER_CODE_POST.
 * @param path        Uri-Path, segments joined with '/', for example "telemetry/temp".
 * @param format      Content-Format or COURIER_FORMAT_NONE.
 * @param lifetime_s  Seconds until the message expires. 0 selects 72 h, which is the limit.
 * @param id          Receives the handle for uplink_done. May be NULL.
 *
 * @retval -ENOTCONN  the binding does not exist
 * @retval -ENOSPC    the queue is full (8 messages)
 * @retval -EMSGSIZE  the message is too large
 * @retval -EIO       the storage failed, or the device has no identity
 * @retval -EBUSY     called from a callback
 */
int courier_send(uint8_t binding, uint8_t code, const char *path, int32_t format,
		 const uint8_t *payload, size_t payload_len, uint32_t lifetime_s, uint32_t *id);

/** State of the device for diagnostics. */
struct courier_status {
	bool has_identity;
	/** Bit n is set if binding n exists. */
	uint8_t bindings;
	/** Bit n is set if binding n has completed its handshake. */
	uint8_t active;
	/** 0 idle, 1 waiting, 2 ready, 3 connected. */
	uint8_t state;
	uint8_t connection_budget;
};

int courier_status_get(struct courier_status *status);

/**
 * @name Provisioning
 * @{
 */

/**
 * Creates the identity: the device generates its static key pair and its credential.
 * The private key never leaves the device. No function of this interface reads it.
 *
 * @param subject     Subject name in the credential, for example a serial number.
 * @param claim_code  NULL, or 16 bytes that receive the code for the local claim
 *                    (spec.md, Section 8.7). The device stores only its hash. With NULL the
 *                    device has no claim permission.
 *
 * @retval -EALREADY  the device has an identity. An identity is never replaced.
 */
int courier_identity_create(const char *subject, uint8_t claim_code[16]);

/**
 * Copies the public credential CRED_I. The operator of a server registers this value.
 * @return the length, or a negative errno value. -ENOENT without an identity.
 */
int courier_credential_get(uint8_t *out, size_t cap);

/**
 * Binds the device to a server.
 *
 * @param server_name  Server name, for example "iot.example.com".
 * @param cred_r       Credential of the server (a CCS), as the operator publishes it.
 */
int courier_bind(const char *server_name, const uint8_t *cred_r, size_t cred_r_len);

/** Opens the local claim window. Call it for the physical action of spec.md, Section 8.7. */
int courier_claim_action(void);

/** @} */

/**
 * @name Records of the application
 *
 * Small records in the storage partition of the stack, for example a setting that the server
 * changed. A record is replaced as a whole. After a power loss the old or the new record
 * exists. The function returns after the record is durable.
 *
 * These functions may be called from a callback. A setting that a request changes is therefore
 * stored before the stack confirms the request.
 *
 * The records are not encrypted. They share the space with the state of the stack: keep them
 * few and small.
 * @{
 */

/** Largest record in bytes. */
#define COURIER_DATA_MAX 512
/** Largest identifier of a record. A larger one returns -EINVAL. */
#define COURIER_DATA_ID_MAX 4095

/** Returns the length, or -ENOENT if the record does not exist. -ENOSPC if cap is too small. */
int courier_data_load(uint16_t id, uint8_t *out, size_t cap);
int courier_data_store(uint16_t id, const uint8_t *data, size_t len);
/** Removing a record that does not exist is no failure. */
int courier_data_remove(uint16_t id);

/** @} */

#ifdef CONFIG_COURIER_FW_UPDATE
/**
 * @name Firmware update
 *
 * The stack verifies the SUIT manifest, loads the image into the MCUboot secondary slot and
 * verifies its digest. It then asks MCUboot for a trial boot and resets the device (src/ota.c).
 * The application must do two things: set the trust anchors, and test the new image.
 *
 * After every courier_start() the application calls courier_fw_trial_pending(). If the result
 * is true, it runs its self test and reports the result. The test should cover the functions
 * without which the product cannot get another update: the start of the application, the
 * storage and the Bluetooth host.
 *
 * An offer with a server check (spec.md, Appendix A, rule 4) is rejected with the error -9:
 * MCUboot does not go back after the confirmation.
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

/** Trust anchors of the update. They are part of the firmware image, not of the storage. */
struct courier_fw_trust {
	uint8_t vendor_id[16];
	uint8_t class_id[16];
	/** Public P-256 keys of the authors, uncompressed SEC1 encoding: 04 || X || Y. */
	uint8_t author_keys[2][65];
	uint8_t author_key_count;
};

/**
 * Sets the trust anchors. Call it before courier_start(). The pointer must stay valid.
 * Without trust anchors the device rejects every offer. During an update of a key the image
 * holds the old key and the new key.
 */
void courier_fw_trust_set(const struct courier_fw_trust *trust);

/**
 * True if a new image runs for the first time and waits for the result of its self test.
 * Without a result within CONFIG_COURIER_FW_TRIAL_TIMEOUT_S the test counts as failed. The stack
 * cannot detect an image that hangs: use a watchdog.
 */
bool courier_fw_trial_pending(void);

/**
 * Reports the result of the self test. With passed = true the function confirms the image to
 * MCUboot and records its sequence number. With passed = false the device resets a few seconds
 * later, and MCUboot restores the previous image.
 *
 * @retval -EINVAL  no test is pending
 */
int courier_fw_trial_result(bool passed);

/**
 * Records the sequence number of the image that the manufacturer installed. The device then
 * rejects offers with this number or a lower one. Without the call a new device accepts every
 * signed manifest, also an old one. The number can only grow. An update sets it by itself.
 *
 * @retval -EINVAL  an update is in progress
 */
int courier_fw_sequence_set(uint64_t sequence);

/** State of the update as in fw-status (spec.md, Appendix A): 0 idle to 8 rejected. */
int courier_fw_state(void);

/** @} */
#endif /* CONFIG_COURIER_FW_UPDATE */

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* COURIER_COURIER_H_ */
