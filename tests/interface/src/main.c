/*
 * Tests of the C interface with the complete module: Rust library, storage, Bluetooth host.
 * The controller is the one of tests/common/fake_hci.c.
 *
 * The stack starts once per process and keeps its state. The tests build on each other. ztest
 * runs them in the order of their names.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#include <courier/courier.h>

#include "fake_hci.h"

#define SERVER_NAME "example.edu"

/* Public test vector: CRED_R of RFC 9529, Section 3. */
static const uint8_t cred_r[] = {
	0xa2, 0x02, 0x6b, 0x65, 0x78, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x2e, 0x65, 0x64, 0x75, 0x08,
	0xa1, 0x01, 0xa5, 0x01, 0x02, 0x02, 0x41, 0x32, 0x20, 0x01, 0x21, 0x58, 0x20, 0xbb, 0xc3,
	0x49, 0x60, 0x52, 0x6e, 0xa4, 0xd3, 0x2e, 0x94, 0x0c, 0xad, 0x2a, 0x23, 0x41, 0x48, 0xdd,
	0xc2, 0x17, 0x91, 0xa1, 0x2a, 0xfb, 0xcb, 0xac, 0x93, 0x62, 0x20, 0x46, 0xdd, 0x44, 0xf0,
	0x22, 0x58, 0x20, 0x45, 0x19, 0xe2, 0x57, 0x23, 0x6b, 0x2a, 0x0c, 0xe2, 0x02, 0x3f, 0x09,
	0x31, 0xf1, 0xf3, 0x86, 0xca, 0x7a, 0xfd, 0xa6, 0x4f, 0xcd, 0xe0, 0x10, 0x8c, 0x22, 0x4c,
	0x51, 0xea, 0xbf, 0x60, 0x72,
};

/* c616955a-b6d2-418a-b730-52c9e8818982 in the byte order of the advertisement. The order is a
 * literal here, so that an error in the encoder does not repeat in the test.
 */
static const uint8_t profile_l[16] = {
	0x82, 0x89, 0x81, 0xe8, 0xc9, 0x52, 0x30, 0xb7,
	0x8a, 0x41, 0xd2, 0xb6, 0x5a, 0x95, 0x16, 0xc6,
};

static int user;
static struct {
	int count;
	uint32_t id;
	enum courier_uplink_status status;
	void *user;
	/* Results of calls inside of the callback. */
	int status_get;
	int send;
	int store;
} done;

static void on_uplink_done(uint32_t id, enum courier_uplink_status st, uint8_t code,
			   const uint8_t *payload, size_t payload_len, void *user_data)
{
	struct courier_status s;

	ARG_UNUSED(code);
	ARG_UNUSED(payload);
	ARG_UNUSED(payload_len);
	done.count++;
	done.id = id;
	done.status = st;
	done.user = user_data;
	done.status_get = courier_status_get(&s);
	done.send = courier_send(0, COURIER_CODE_POST, "x", COURIER_FORMAT_NONE, NULL, 0, 0, NULL);
	done.store = courier_data_store(1, (const uint8_t *)"nested", 6);
}

static const struct courier_callbacks callbacks = {.uplink_done = on_uplink_done};

static struct courier_status status(void)
{
	struct courier_status s = {0};

	zassert_ok(courier_status_get(&s));
	return s;
}

/* native_sim keeps the flash file of an earlier run. */
static void *erase_storage(void)
{
	zassert_ok(flash_flatten(PARTITION_DEVICE(storage_partition),
				 PARTITION_OFFSET(storage_partition),
				 PARTITION_SIZE(storage_partition)));
	return NULL;
}

ZTEST_SUITE(interface, NULL, erase_storage, NULL, NULL, NULL);

ZTEST(interface, test_01_before_the_start)
{
	struct courier_status s;
	uint8_t buf[8];

	zassert_equal(courier_status_get(&s), -EAGAIN);
	zassert_equal(courier_send(0, COURIER_CODE_POST, "x", 0, NULL, 0, 0, NULL), -EAGAIN);
	zassert_equal(courier_identity_create("a", NULL), -EAGAIN);
	zassert_equal(courier_credential_get(buf, sizeof(buf)), -EAGAIN);
	zassert_equal(courier_bind(SERVER_NAME, cred_r, sizeof(cred_r)), -EAGAIN);
	zassert_equal(courier_claim_action(), -EAGAIN);
	zassert_equal(courier_recovery_after_401_set(4), -EAGAIN);
	zassert_equal(courier_data_load(1, buf, sizeof(buf)), -EAGAIN);
	/* The Bluetooth host is not ready. A later start succeeds. */
	zassert_equal(courier_start(&callbacks, &user), -EAGAIN);
	zassert_ok(bt_enable(NULL));
	zassert_ok(courier_start(&callbacks, &user));
	zassert_equal(courier_start(&callbacks, &user), -EALREADY);
}

ZTEST(interface, test_02_without_identity)
{
	struct courier_status s = status();
	uint8_t buf[COURIER_CRED_MAX];
	int r;

	zassert_false(s.has_identity);
	zassert_equal(s.bindings, 0);
	zassert_equal(courier_credential_get(buf, sizeof(buf)), -ENOENT);
	r = courier_send(0, COURIER_CODE_POST, "x", 0, NULL, 0, 0, NULL);
	zassert_equal(r, -EIO, "%d", r);
	zassert_true(courier_bind(SERVER_NAME, cred_r, sizeof(cred_r)) < 0);
	k_sleep(K_HOURS(1));
	zassert_equal(fake_adv.starts, 0, "a device without an identity is silent");
}

ZTEST(interface, test_03_identity)
{
	static uint8_t cred[COURIER_CRED_MAX], again[COURIER_CRED_MAX];
	uint8_t code[16] = {0};
	static const uint8_t zero[16];
	char subject[256];
	int n;

	memset(subject, 'a', sizeof(subject) - 1);
	subject[sizeof(subject) - 1] = '\0';
	zassert_equal(courier_identity_create(NULL, NULL), -EINVAL);
	zassert_true(courier_identity_create(subject, NULL) < 0, "subject too long");
	zassert_false(status().has_identity);

	zassert_ok(courier_identity_create("test-1", code));
	zassert_true(status().has_identity);
	zassert_not_equal(memcmp(code, zero, sizeof(code)), 0, "no claim code");
	n = courier_credential_get(cred, sizeof(cred));
	zassert_true(n > 90 && n <= COURIER_CRED_MAX, "%d", n);
	zassert_equal(cred[0], 0xa2, "a map with 2 entries");
	zassert_true(courier_credential_get(again, 8) < 0, "buffer too small");

	zassert_equal(courier_identity_create("test-2", code), -EALREADY);
	zassert_equal(courier_credential_get(again, sizeof(again)), n);
	zassert_mem_equal(cred, again, n);
	k_sleep(K_HOURS(1));
	zassert_equal(fake_adv.starts, 0, "a device without a binding is silent");
}

ZTEST(interface, test_04_bind)
{
	uint8_t bad[sizeof(cred_r)];

	zassert_equal(courier_bind(NULL, cred_r, sizeof(cred_r)), -EINVAL);
	zassert_equal(courier_bind(SERVER_NAME, NULL, 0), -EINVAL);
	for (size_t n = 0; n < sizeof(cred_r); n++) {
		zassert_true(courier_bind(SERVER_NAME, cred_r, n) < 0, "cut at %u",
			     (unsigned int)n);
	}
	memcpy(bad, cred_r, sizeof(bad));
	/* Bytes 28 to 59 are the x coordinate. This value exceeds the prime of the field. */
	memset(&bad[28], 0xff, 32);
	zassert_true(courier_bind(SERVER_NAME, bad, sizeof(bad)) < 0, "no point of the curve");
	zassert_equal(status().bindings, 0);

	zassert_true(courier_bind_with_reserve(SERVER_NAME, cred_r, sizeof(cred_r), cred_r,
					       sizeof(cred_r)) < 0, "two equal credentials");
	zassert_true(courier_bind_with_reserve(SERVER_NAME, cred_r, sizeof(cred_r), bad,
					       sizeof(bad)) < 0, "a bad reserve");
	zassert_true(courier_bind_with_reserve(SERVER_NAME, cred_r, sizeof(cred_r), NULL, 7) < 0,
		     "a length without a reserve");
	zassert_equal(status().bindings, 0);
	zassert_equal(courier_bind(SERVER_NAME, cred_r, sizeof(cred_r)), 0, "binding 0");
	zassert_equal(status().bindings, 1);
	zassert_equal(status().active, 0);
}

/* While a message waits, the port sends the discovery and the wake advertisement in turn. The
 * controller of the test shows only the current one.
 */
static void wait_for_discovery_adv(void)
{
	for (int i = 0; i < 300 && fake_adv.len != 31; i++) {
		k_sleep(K_MSEC(10));
	}
	zassert_equal(fake_adv.len, 31, "no discovery advertisement in 3 s");
}

ZTEST(interface, test_05_advertisement)
{
	uint8_t eid[8], address[6];
	uint32_t changes = 0;

	k_sleep(K_SECONDS(5));
	zassert_true(fake_adv.enabled);
	/* One field: length 27, type 0x21 (service data, 128-bit UUID), UUID, 10 bytes. The
	 * flags field takes the other 3 bytes.
	 */
	wait_for_discovery_adv();
	zassert_mem_equal(fake_adv.data, ((const uint8_t[]){0x02, 0x01, 0x06, 0x1b, 0x21}), 5);
	zassert_mem_equal(&fake_adv.data[5], profile_l, 16);
	zassert_equal(fake_adv.data[21] >> 5, 1, "protocol version");
	zassert_equal(fake_adv.data[21] & 1, 1, "DATA_READY: the handshake waits");
	zassert_equal(fake_adv.type, BT_HCI_ADV_IND);
	zassert_equal(fake_adv.own_addr_type, BT_HCI_OWN_ADDR_RANDOM);
	zassert_equal(fake_adv.address[5] >> 6, 0, "non-resolvable private address");
	zassert_equal(fake_adv.interval_min, fake_adv.interval_max);
	/* No name and no credential in the clear. */
	for (int i = 0; i + 4 <= 31; i++) {
		zassert_not_equal(memcmp(&fake_adv.data[i], "test", 4), 0);
	}

	/* EID_hs of the first handshake stays constant (spec.md, Section 3.3). The address changes
	 * with the counter value n: every 15 minutes.
	 */
	memcpy(eid, &fake_adv.data[23], 8);
	k_sleep(K_HOURS(1));
	memcpy(address, fake_adv.address, 6);
	for (int i = 0; i < 24 * 60; i++) {
		k_sleep(K_MINUTES(1));
		changes += memcmp(address, fake_adv.address, 6) != 0;
		memcpy(address, fake_adv.address, 6);
		zassert_true(fake_adv.enabled);
		wait_for_discovery_adv();
		zassert_mem_equal(eid, &fake_adv.data[23], 8);
	}
	zassert_true(changes >= 95, "%u changes of the address in 24 h", changes);
}

ZTEST(interface, test_05b_calls_in_a_callback)
{
	uint32_t id = 0;

	zassert_ok(courier_send(0, COURIER_CODE_POST, "x", COURIER_FORMAT_NONE, NULL, 0, 60, &id));
	k_sleep(K_SECONDS(50));
	zassert_equal(done.count, 0);
	k_sleep(K_SECONDS(20));
	zassert_equal(done.count, 1);
	zassert_equal(done.id, id);
	zassert_equal(done.status, COURIER_UPLINK_EXPIRED);
	zassert_equal_ptr(done.user, &user);
	zassert_equal(done.status_get, -EBUSY);
	zassert_equal(done.send, -EBUSY);
	zassert_ok(done.store);
}

ZTEST(interface, test_06_send)
{
	static uint8_t large[4096];
	uint32_t id[8];
	uint32_t n;
	int r = 0;

	zassert_equal(courier_send(0, COURIER_CODE_POST, NULL, 0, NULL, 0, 0, NULL), -EINVAL);
	zassert_equal(courier_send(0, COURIER_CODE_POST, "x", 0, NULL, 1, 0, NULL), -EINVAL);
	zassert_equal(courier_send(1, COURIER_CODE_POST, "x", 0, NULL, 0, 0, NULL), -ENOTCONN);
	zassert_true(courier_send(200, COURIER_CODE_POST, "x", 0, NULL, 0, 0, NULL) < 0);
	zassert_equal(courier_send(0, COURIER_CODE_POST, "x", 0, large, sizeof(large), 0, NULL),
		      -EMSGSIZE);
	for (n = 0; n < 9; n++) {
		r = courier_send(0, COURIER_CODE_POST, "telemetry/temp", COURIER_FORMAT_TEXT,
				 (const uint8_t *)"21.50", 5, 0, n < 8 ? &id[n] : NULL);
		if (r != 0) {
			break;
		}
		for (uint32_t i = 0; i < n; i++) {
			zassert_not_equal(id[i], id[n], "handles must differ");
		}
	}
	zassert_equal(n, 8, "%u messages, then %d", n, r);
	zassert_equal(r, -ENOSPC);
}

ZTEST(interface, test_07_data_records)
{
	static uint8_t in[COURIER_DATA_MAX + 1], out[COURIER_DATA_MAX + 1];
	int r;

	r = courier_data_load(1, out, sizeof(out));
	zassert_equal(r, 6, "written in the callback: %d", r);
	zassert_mem_equal(out, "nested", 6);
	zassert_equal(courier_data_load(2, out, sizeof(out)), -ENOENT);
	memset(in, 7, sizeof(in));
	zassert_equal(courier_data_store(2, in, COURIER_DATA_MAX + 1), -EINVAL);
	zassert_ok(courier_data_store(2, in, COURIER_DATA_MAX));
	zassert_equal(courier_data_load(2, out, COURIER_DATA_MAX - 1), -ENOSPC);
	zassert_equal(courier_data_load(2, out, sizeof(out)), COURIER_DATA_MAX);
	zassert_mem_equal(in, out, COURIER_DATA_MAX);
	zassert_ok(courier_data_store(2, NULL, 0));
	zassert_equal(courier_data_load(2, out, sizeof(out)), 0, "an empty record exists");
	zassert_ok(courier_data_remove(2));
	zassert_ok(courier_data_remove(2));
	zassert_equal(courier_data_load(2, out, sizeof(out)), -ENOENT);
	zassert_ok(courier_data_store(COURIER_DATA_ID_MAX, in, 1));
	zassert_equal(courier_data_store(COURIER_DATA_ID_MAX + 1, in, 1), -EINVAL);
	zassert_equal(courier_data_load(1, NULL, 1), -EINVAL);
	zassert_equal(courier_recovery_after_401_set(0), -EINVAL);
	zassert_equal(courier_recovery_after_401_set(25), -EINVAL);
	zassert_ok(courier_recovery_after_401_set(24));
}

/* Connects and enables notifications. Returns the handle of the characteristic value. */
static uint16_t open_session(void)
{
	const struct bt_gatt_attr *value = bt_gatt_find_by_uuid(NULL, 0, BT_UUID_DECLARE_128(
		BT_UUID_128_ENCODE(0x6618bec3, 0xcc2b, 0x4b70, 0xa36a, 0xa9809677fdec)));
	uint16_t handle = bt_gatt_attr_get_handle(value);
	uint8_t pdu[247];

	/* Without a connection budget the device advertises, but is not connectable. */
	for (int i = 0; i < 48 * 60 && !(fake_adv.enabled && fake_adv.type == BT_HCI_ADV_IND);
	     i++) {
		k_sleep(K_MINUTES(1));
	}
	zassert_true(fake_adv.enabled && fake_adv.type == BT_HCI_ADV_IND, "not connectable");
	fake_hci_connect();
	fake_hci_att_send((const uint8_t[]){0x02, 247, 0}, 3);
	zassert_equal(fake_hci_att_receive(pdu, sizeof(pdu), 1000), 3);
	fake_hci_att_send((const uint8_t[]){0x12, handle + 1, 0, 1, 0}, 5);
	zassert_equal(fake_hci_att_receive(pdu, sizeof(pdu), 1000), 1);
	return handle;
}

ZTEST(interface, test_08_session)
{
	static uint8_t pdu[247];
	int n;

	(void)open_session();
	/* First frame: `info`, entry 254, with the server name. */
	n = fake_hci_att_receive(pdu, sizeof(pdu), 5000);
	zassert_true(n > 10, "%d", n);
	zassert_equal(pdu[0], 0x1b, "a notification");
	zassert_equal(pdu[4], 254);
	zassert_equal(status().state, 3, "connected");
	fake_hci_disconnect();
	k_sleep(K_SECONDS(1));
	zassert_not_equal(status().state, 3);
}

/* Frames of an attacker: arbitrary bytes and lengths. The stack must stay alive. */
ZTEST(interface, test_09_invalid_frames)
{
	static uint8_t pdu[247];
	uint32_t x = 0x12345678;

	for (int session = 0; session < 20; session++) {
		uint16_t handle = open_session();

		for (int i = 0; i < 50 && fake_hci_connected(); i++) {
			size_t len;

			for (size_t k = 0; k < sizeof(pdu); k++) {
				x ^= x << 13;
				x ^= x >> 17;
				x ^= x << 5;
				pdu[k] = (uint8_t)x;
			}
			len = 3 + (x >> 8) % 245;
			pdu[0] = 0x52;
			pdu[1] = (uint8_t)handle;
			pdu[2] = 0;
			fake_hci_att_send(pdu, len);
			k_sleep(K_MSEC(20));
		}
		if (fake_hci_connected()) {
			fake_hci_disconnect();
		}
		k_sleep(K_SECONDS(1));
		zassert_equal(status().bindings, 1);
	}
}

/* More frames than the queue holds, while the thread of the stack cannot run. */
static void find_courier(const struct k_thread *thread, void *out)
{
	const char *name = k_thread_name_get((k_tid_t)thread);

	if (name != NULL && strcmp(name, "courier") == 0) {
		*(k_tid_t *)out = (k_tid_t)thread;
	}
}

/* More frames than the queue has entries. They wait while the Courier thread works. */
ZTEST(interface, test_10_a_burst_of_frames_keeps_the_session)
{
	uint16_t handle = open_session();
	uint8_t pdu[23] = {0x52, (uint8_t)handle, 0};

	k_sleep(K_SECONDS(1));
	zassert_true(fake_hci_connected());
	for (int i = 0; i < 3 * CONFIG_COURIER_EVENT_QUEUE_SIZE; i++) {
		fake_hci_att_send(pdu, sizeof(pdu));
	}
	k_sleep(K_SECONDS(1));
	zassert_true(fake_hci_connected());
	zassert_equal(status().state, 3);
	fake_hci_disconnect();
}

/* The Courier thread does not run for longer than the queue waits. */
ZTEST(interface, test_11_queue_overflow_ends_the_session)
{
	uint16_t handle = open_session();
	uint8_t pdu[23] = {0x52, (uint8_t)handle, 0};
	k_tid_t courier = NULL;

	k_thread_foreach(find_courier, &courier);
	zassert_not_null(courier);
	k_sleep(K_SECONDS(1));
	zassert_true(fake_hci_connected());
	k_thread_suspend(courier);
	for (int i = 0; i < CONFIG_COURIER_EVENT_QUEUE_SIZE + 1; i++) {
		fake_hci_att_send(pdu, sizeof(pdu));
	}
	k_sleep(K_SECONDS(3));
	k_thread_resume(courier);
	k_sleep(K_SECONDS(1));
	zassert_false(fake_hci_connected());
	zassert_not_equal(status().state, 3);
	/* The next session works. */
	(void)open_session();
	k_sleep(K_SECONDS(1));
	zassert_true(fake_hci_connected());
	zassert_equal(status().state, 3);
	fake_hci_disconnect();
}
