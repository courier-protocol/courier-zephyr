/*
 * Tests of the Bluetooth port: what reaches the controller for a given list of advertising
 * entries, and what the port reports about a connection.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/logging/log.h>
#include <zephyr/ztest.h>

#include <courier/courier_rs.h>

#include "fake_hci.h"

LOG_MODULE_REGISTER(courier, CONFIG_COURIER_LOG_LEVEL);

#define TRANSFER_UUID BT_UUID_DECLARE_128( \
	BT_UUID_128_ENCODE(0x6618bec3, 0xcc2b, 0x4b70, 0xa36a, 0xa9809677fdec))

struct posted {
	uint8_t kind;
	uint16_t mtu;
	uint16_t len;
	uint8_t data[244];
};
K_MSGQ_DEFINE(posted, sizeof(struct posted), 16, 4);

/* The function of courier.c that the port calls. */
void courier_post_event(uint8_t kind, uint16_t att_mtu, const uint8_t *data, size_t len)
{
	static struct posted p;

	p.kind = kind;
	p.mtu = att_mtu;
	p.len = (uint16_t)len;
	zassert_true(len <= sizeof(p.data));
	if (len > 0) {
		memcpy(p.data, data, len);
	}
	zassert_ok(k_msgq_put(&posted, &p, K_NO_WAIT));
}

static struct posted next_event(void)
{
	static struct posted p;

	zassert_ok(k_msgq_get(&posted, &p, K_SECONDS(2)), "no event");
	return p;
}

/* A field of type 0x21 with 28 bytes, filled with `tag`. */
static struct courier_adv_set entry(uint8_t tag, bool connectable, uint32_t interval_ms)
{
	struct courier_adv_set s = {
		.len = 31,
		.connectable = connectable,
		.interval_us = interval_ms * 1000U,
	};

	memset(s.data, tag, sizeof(s.data));
	s.data[0] = 2;
	s.data[1] = 0x01;
	s.data[2] = 0x06;
	s.data[3] = 27;
	s.data[4] = 0x21;
	return s;
}

static void *setup(void)
{
	struct courier_adv_set s = entry(1, true, 1000);

	zassert_equal(courier_port_ble_init(), -EAGAIN, "before bt_enable");
	zassert_equal(courier_port_ble_advertise(&s, 1), -EINVAL, "before the initialization");
	zassert_ok(bt_enable(NULL));
	zassert_ok(courier_port_ble_init());
	return NULL;
}

static void before(void *f)
{
	ARG_UNUSED(f);
	if (fake_hci_connected()) {
		fake_hci_disconnect();
	}
	fake_hci_fail_starts(0, 0);
	zassert_ok(courier_port_ble_advertise(NULL, 0));
	k_sleep(K_SECONDS(1));
	k_msgq_purge(&posted);
}

ZTEST_SUITE(ble_port, NULL, setup, before, NULL, NULL);

ZTEST(ble_port, test_data_reaches_the_controller_unchanged)
{
	struct courier_adv_set s = entry(0xa5, true, 1000);
	uint8_t first[6];

	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_true(fake_adv.enabled);
	zassert_equal(fake_adv.len, 31);
	zassert_mem_equal(fake_adv.data, s.data, 31);
	zassert_equal(fake_adv.type, BT_HCI_ADV_IND);
	/* 1000 ms in units of 0.625 ms. */
	zassert_equal(fake_adv.interval_min, 1600);
	zassert_equal(fake_adv.interval_max, 1600);
	/* A non-resolvable private address: the two most significant bits are 0. */
	zassert_equal(fake_adv.own_addr_type, BT_HCI_OWN_ADDR_RANDOM);
	zassert_equal(fake_adv.address[5] >> 6, 0);
	memcpy(first, fake_adv.address, 6);

	/* The sequence of the state machine when the EID changes. */
	zassert_equal(courier_port_ble_rotate_address(), -EBUSY, "not while advertising");
	zassert_ok(courier_port_ble_advertise(NULL, 0));
	zassert_false(fake_adv.enabled);
	zassert_ok(courier_port_ble_rotate_address());
	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_true(fake_adv.enabled);
	zassert_not_equal(memcmp(first, fake_adv.address, 6), 0, "the address must change");
	zassert_equal(fake_adv.address[5] >> 6, 0);
}

ZTEST(ble_port, test_not_connectable)
{
	struct courier_adv_set s = entry(1, false, 1000);

	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_equal(fake_adv.type, BT_HCI_ADV_NONCONN_IND);
	s.connectable = 1;
	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_true(fake_adv.enabled);
	zassert_equal(fake_adv.type, BT_HCI_ADV_IND);
}

ZTEST(ble_port, test_new_data_and_new_interval)
{
	struct courier_adv_set s = entry(1, true, 1000);
	uint32_t starts;

	zassert_ok(courier_port_ble_advertise(&s, 1));
	starts = fake_adv.starts;
	/* New data alone: no new start. */
	s = entry(2, true, 1000);
	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_equal(fake_adv.starts, starts);
	zassert_mem_equal(fake_adv.data, s.data, 31);
	/* A new interval needs a new start. */
	s = entry(2, true, 5000);
	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_equal(fake_adv.starts, starts + 1);
	zassert_equal(fake_adv.interval_min, 8000);
	zassert_true(fake_adv.enabled);
}

ZTEST(ble_port, test_entries_alternate)
{
	struct courier_adv_set s[2] = {entry(1, true, 1000), entry(2, true, 1000)};
	unsigned int seen[3] = {0};

	zassert_ok(courier_port_ble_advertise(s, 2));
	k_sleep(K_MSEC(500));
	for (int i = 0; i < 20; i++) {
		uint8_t tag = fake_adv.data[30];

		zassert_true(tag == 1 || tag == 2);
		zassert_mem_equal(fake_adv.data, s[tag - 1].data, 31);
		seen[tag]++;
		k_sleep(K_SECONDS(1));
	}
	zassert_equal(seen[1], 10);
	zassert_equal(seen[2], 10);
	/* One entry again: the data stays. */
	zassert_ok(courier_port_ble_advertise(&s[1], 1));
	for (int i = 0; i < 3; i++) {
		zassert_equal(fake_adv.data[30], 2);
		k_sleep(K_SECONDS(1));
	}
}

ZTEST(ble_port, test_invalid_entries)
{
	struct courier_adv_set s[2] = {entry(1, true, 1000), entry(2, false, 1000)};
	static struct courier_adv_set many[COURIER_ADV_SETS_MAX + 1];

	zassert_equal(courier_port_ble_advertise(s, 2), -EINVAL, "mixed types");
	zassert_equal(courier_port_ble_advertise(many, ARRAY_SIZE(many)), -EINVAL);
	s[0].len = 32;
	zassert_equal(courier_port_ble_advertise(s, 1), -EINVAL, "too long");
	s[0].len = 31;
	s[0].data[3] = 28;
	zassert_equal(courier_port_ble_advertise(s, 1), -EINVAL, "a field beyond the end");
	s[0].data[3] = 0;
	zassert_equal(courier_port_ble_advertise(s, 1), -EINVAL, "an empty field");
	zassert_false(fake_adv.enabled);
}

ZTEST(ble_port, test_failed_start_is_repeated)
{
	struct courier_adv_set s = entry(1, true, 1000);

	fake_hci_fail_starts(3, BT_HCI_ERR_CMD_DISALLOWED);
	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_false(fake_adv.enabled);
	k_sleep(K_SECONDS(2));
	zassert_true(fake_adv.enabled);
	zassert_mem_equal(fake_adv.data, s.data, 31);

	/* No repetition after the state machine stopped the advertising. */
	zassert_ok(courier_port_ble_advertise(NULL, 0));
	fake_hci_fail_starts(1, BT_HCI_ERR_CMD_DISALLOWED);
	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_ok(courier_port_ble_advertise(NULL, 0));
	k_sleep(K_SECONDS(2));
	zassert_false(fake_adv.enabled);
}

ZTEST(ble_port, test_connection)
{
	struct courier_adv_set s = entry(1, true, 1000);
	const struct bt_gatt_attr *value = bt_gatt_find_by_uuid(NULL, 0, TRANSFER_UUID);
	uint16_t handle;
	static uint8_t pdu[247];
	static const uint8_t frame[4] = {1, 2, 3, 4};
	struct posted e;

	zassert_not_null(value);
	handle = bt_gatt_attr_get_handle(value);
	zassert_ok(courier_port_ble_advertise(&s, 1));
	zassert_equal(courier_port_ble_notify(frame, 4), -ENOTCONN);

	fake_hci_connect();
	zassert_equal(next_event().kind, COURIER_RS_EV_CONNECTED);
	zassert_equal(courier_port_ble_rotate_address(), -EBUSY, "not while connected");

	/* Exchange MTU Request, 247. */
	fake_hci_att_send((const uint8_t[]){0x02, 247, 0}, 3);
	zassert_equal(fake_hci_att_receive(pdu, sizeof(pdu), 1000), 3);
	zassert_equal(pdu[0], 0x03);
	zassert_equal(pdu[1], 247);
	e = next_event();
	zassert_equal(e.kind, COURIER_RS_EV_MTU_CHANGED);
	zassert_equal(e.mtu, 247);

	/* Write Request to the CCC descriptor. */
	fake_hci_att_send((const uint8_t[]){0x12, handle + 1, 0, 1, 0}, 5);
	zassert_equal(fake_hci_att_receive(pdu, sizeof(pdu), 1000), 1);
	zassert_equal(pdu[0], 0x13);
	e = next_event();
	zassert_equal(e.kind, COURIER_RS_EV_NOTIFICATIONS_ENABLED);
	zassert_equal(e.mtu, 247);

	/* Write Command with the largest frame. */
	memset(pdu, 0x5a, sizeof(pdu));
	pdu[0] = 0x52;
	pdu[1] = (uint8_t)handle;
	pdu[2] = 0;
	fake_hci_att_send(pdu, 247);
	e = next_event();
	zassert_equal(e.kind, COURIER_RS_EV_FRAME);
	zassert_equal(e.len, 244);
	zassert_mem_equal(e.data, &pdu[3], 244);

	/* Notification. */
	zassert_ok(courier_port_ble_notify(frame, 4));
	zassert_equal(fake_hci_att_receive(pdu, sizeof(pdu), 1000), 7);
	zassert_equal(pdu[0], 0x1b);
	zassert_equal(pdu[1], handle);
	zassert_mem_equal(&pdu[3], frame, 4);

	/* The device ends the connection and advertises again. The host may still hold the
	 * connection object: the port repeats the start.
	 */
	zassert_ok(courier_port_ble_disconnect());
	zassert_equal(next_event().kind, COURIER_RS_EV_DISCONNECTED);
	zassert_ok(courier_port_ble_disconnect(), "without a connection");
	zassert_ok(courier_port_ble_advertise(&s, 1));
	k_sleep(K_MSEC(100));
	zassert_true(fake_adv.enabled);
	zassert_equal(fake_adv.type, BT_HCI_ADV_IND);
}
