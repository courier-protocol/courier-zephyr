/*
 * Client interface without a gateway: states, observers, results, limits. The scenarios of
 * scripts/sim/system.py test the exchange with a server.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include <courier/client.h>
#include <courier/courier_rs.h>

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

/* A radio without a listener. */
int courier_port_ble_init(void)
{
	return 0;
}
static uint32_t interval_us;

int courier_port_ble_advertise(const struct courier_adv_set *sets, size_t count)
{
	if (count > 0) {
		interval_us = sets[0].interval_us;
	}
	return 0;
}
int courier_port_ble_rotate_address(void)
{
	return 0;
}
int courier_port_ble_notify(const uint8_t *frame, size_t len)
{
	ARG_UNUSED(frame);
	ARG_UNUSED(len);
	return -ENOTCONN;
}
int courier_port_ble_disconnect(void)
{
	return 0;
}

static int user;
static enum courier_client_state seen[4];
static size_t seen_count;
static size_t observed;
static int results, send_in_callback;
static struct courier_result last;

static void on_state(enum courier_client_state state, void *user_data)
{
	zassert_equal_ptr(user_data, &user);
	if (seen_count < ARRAY_SIZE(seen)) {
		seen[seen_count++] = state;
	}
}

static void on_observed(enum courier_client_state state, void *user_data)
{
	zassert_equal_ptr(user_data, &observed);
	zassert_equal(state, courier_client_state());
	observed++;
}
COURIER_STATE_OBSERVER_DEFINE(observer, on_observed, &observed);

static void on_result(const struct courier_result *result, void *user_data)
{
	zassert_equal_ptr(user_data, &user);
	results++;
	last = *result;
	send_in_callback = courier_client_send_text("again", "x", NULL, NULL);
}

static int send_short(void)
{
	return courier_client_send_message(&(struct courier_message){
		.path = "value",
		.format = COURIER_FORMAT_TEXT,
		.payload = "1",
		.payload_len = 1,
		.lifetime_s = 60,
		.result = on_result,
		.user_data = &user,
	});
}

ZTEST(client, test_1_start)
{
	const struct courier_client_config config = {
		.state_changed = on_state,
		.user_data = &user,
	};

	zassert_equal(courier_client_state(), COURIER_CLIENT_STOPPED);
	zassert_equal(courier_client_send_text("a", "b", NULL, NULL), -EAGAIN);
	zassert_ok(courier_client_start(&config));
	zassert_equal(courier_client_start(&config), -EALREADY);
	zassert_equal(courier_client_state(), COURIER_CLIENT_UNPROVISIONED);
	zassert_equal(courier_client_send_text("a", "b", NULL, NULL), -ENOTCONN);
	zassert_equal(courier_client_wait_ready(K_SECONDS(5)), -EAGAIN);
	zassert_equal(seen_count, 1);
	zassert_equal(seen[0], COURIER_CLIENT_UNPROVISIONED);
	zassert_equal(observed, 1);
}

ZTEST(client, test_2_provisioned)
{
	zassert_ok(courier_identity_create("client-test", NULL));
	k_sleep(K_SECONDS(1));
	zassert_equal(courier_client_state(), COURIER_CLIENT_UNPROVISIONED);
	zassert_equal(courier_bind(SERVER_NAME, cred_r, sizeof(cred_r)), 0);
	k_sleep(K_SECONDS(1));
	zassert_equal(courier_client_state(), COURIER_CLIENT_CONNECTING);
	zassert_equal(seen_count, 2);
	zassert_equal(observed, 2);
	/* The first message of the key exchange waits. The interval of the configuration is below the
	 * 152.5 ms for this state, so it counts here too.
	 */
	zassert_equal(interval_us, CONFIG_COURIER_ADV_INTERVAL_IDLE_US);
}

ZTEST(client, test_3_messages)
{
	static const uint8_t large[600];

	zassert_equal(courier_client_send_message(NULL), -EINVAL);
	zassert_equal(courier_client_send_text(NULL, "x", NULL, NULL), -EINVAL);
	zassert_equal(courier_client_send_text("a", NULL, NULL, NULL), -EINVAL);
	zassert_equal(courier_client_send("a", COURIER_FORMAT_CBOR, NULL, 1, NULL, NULL), -EINVAL);
	zassert_equal(courier_client_send("a", COURIER_FORMAT_CBOR, large, sizeof(large), NULL,
					  NULL), -EMSGSIZE);

	/* Two rounds: the results of the first one free their places. */
	for (int round = 1; round <= 2; round++) {
		for (int i = 0; i < 8; i++) {
			zassert_ok(send_short(), "message %d", i);
		}
		zassert_equal(send_short(), -ENOSPC);
		zassert_equal(courier_client_send_text("a", "b", NULL, NULL), -ENOSPC);
		k_sleep(K_SECONDS(120));
		zassert_equal(results, 8 * round, "%d results", results);
		zassert_equal(last.status, -ETIMEDOUT);
		zassert_equal(last.code, 0);
		zassert_false(courier_result_ok(&last));
		zassert_equal(send_in_callback, -EBUSY);
	}
}

ZTEST(client, test_4_helpers)
{
	uint8_t buf[4];
	struct courier_response r = {.payload = buf, .payload_cap = sizeof(buf)};

	zassert_equal(courier_respond_text(&r, "12345"), -EMSGSIZE);
	zassert_equal(r.payload_len, 0);
	zassert_ok(courier_respond_text(&r, "1234"));
	zassert_equal(r.payload_len, 4);
	zassert_equal(r.content_format, COURIER_FORMAT_TEXT);
	zassert_ok(courier_respond(&r, COURIER_FORMAT_NONE, NULL, 0));
	zassert_true(courier_result_ok(&(struct courier_result){.code = COURIER_CODE_CHANGED}));
	zassert_false(courier_result_ok(&(struct courier_result){.code = COURIER_CODE_NOT_FOUND}));
	zassert_str_equal(courier_client_state_name(COURIER_CLIENT_READY), "ready");
}

ZTEST_SUITE(client, NULL, NULL, NULL, NULL, NULL);
