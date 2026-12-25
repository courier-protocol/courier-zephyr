/*
 * Courier port: Bluetooth LE peripheral on the Zephyr host.
 *
 * - GATT service of Profile L with the Courier Transfer characteristic (spec.md, Section 4.2).
 * - Legacy advertising. Several entries alternate: a delayable work item changes the
 *   advertising data once per interval. This works with every controller, also with the
 *   virtual controller of the tests. Advertising sets of the controller are a later option.
 * - Private address. The port advertises with a non-resolvable private address
 *   (BT_LE_ADV_OPT_USE_NRPA). The host creates a new address at every start of advertising.
 *   The address therefore changes at least as often as the EID: at the address change of
 *   the state machine, and also after each connection and each change between connectable
 *   and non-connectable advertising. The port needs no pairing code (CONFIG_BT_SMP is off)
 *   and no identity resolving key.
 *
 * A start that fails is repeated. The common reason: the host still holds the connection
 * object of the last connection (CONFIG_BT_MAX_CONN=1). The host then calls `recycled`.
 *
 * docs/testing.md lists the tests.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <courier/courier_rs.h>

LOG_MODULE_DECLARE(courier, CONFIG_COURIER_LOG_LEVEL);

/* Profile L, c616955a-b6d2-418a-b730-52c9e8818982 */
#define SERVICE_UUID BT_UUID_128_ENCODE(0xc616955a, 0xb6d2, 0x418a, 0xb730, 0x52c9e8818982)
/* Courier Transfer, 6618bec3-cc2b-4b70-a36a-a9809677fdec */
#define TRANSFER_UUID BT_UUID_128_ENCODE(0x6618bec3, 0xcc2b, 0x4b70, 0xa36a, 0xa9809677fdec)

static const struct bt_uuid_128 service_uuid = BT_UUID_INIT_128(SERVICE_UUID);
static const struct bt_uuid_128 transfer_uuid = BT_UUID_INIT_128(TRANSFER_UUID);

BUILD_ASSERT(CONFIG_BT_L2CAP_TX_MTU - 3 <= CONFIG_COURIER_ATT_VALUE_MAX,
	     "an attribute value must fit one event of the Courier thread");

#define AD_FIELDS_MAX 4

/* Pause before a failed start or update is repeated, if `recycled` does not come first. */
#define RETRY K_MSEC(500)

static struct courier_adv_set sets[COURIER_ADV_SETS_MAX];
/* 0: the state machine wants no advertising. */
static size_t set_count;
static size_t set_next;
static bool advertising;
static bool advertising_connectable;
static uint32_t advertising_interval;
static bool ready;
static struct bt_conn *conn;
/* Protects the variables above. */
static K_MUTEX_DEFINE(ble_lock);
/* Changes the entry, or repeats a failed start. */
static struct k_work_delayable adv_work;

/* Splits raw advertising data into the fields that the host interface takes. */
static int parse_ad(const struct courier_adv_set *set, struct bt_data *ad, size_t *count)
{
	size_t pos = 0;

	*count = 0;
	if (set->len > sizeof(set->data)) {
		return -EINVAL;
	}
	while (pos < set->len) {
		uint8_t len = set->data[pos];

		if (len == 0 || pos + 1 + len > set->len || *count == AD_FIELDS_MAX) {
			return -EINVAL;
		}
		ad[*count].type = set->data[pos + 1];
		ad[*count].data_len = len - 1;
		ad[*count].data = &set->data[pos + 2];
		(*count)++;
		pos += 1U + len;
	}
	return 0;
}

static int stop_locked(void)
{
	/* Always asks the host. `advertising` can be wrong for a moment: a connection can arrive
	 * while this thread changes the advertising. The host returns 0 if nothing is on air.
	 */
	int r = bt_le_adv_stop();

	advertising = r != 0;
	return r;
}

/* Brings the entry `set_next` on air. */
static int start_locked(void)
{
	const struct courier_adv_set *set = &sets[set_next % set_count];
	struct bt_data ad[AD_FIELDS_MAX];
	size_t ad_count;
	/* Units of 0.625 ms. */
	uint32_t interval = set->interval_us / 625U;
	struct bt_le_adv_param param = {
		.id = BT_ID_DEFAULT,
		.options = BT_LE_ADV_OPT_USE_NRPA | (set->connectable ? BT_LE_ADV_OPT_CONN : 0),
		.interval_min = interval,
		.interval_max = interval,
	};
	int r = parse_ad(set, ad, &ad_count);

	if (r != 0) {
		return r;
	}
	r = bt_le_adv_start(&param, ad, ad_count, NULL, 0);
	advertising = r == 0;
	advertising_connectable = set->connectable != 0;
	advertising_interval = set->interval_us;
	return r;
}

static int update_locked(void)
{
	const struct courier_adv_set *set = &sets[set_next % set_count];
	struct bt_data ad[AD_FIELDS_MAX];
	size_t ad_count;
	int r = parse_ad(set, ad, &ad_count);

	if (r != 0) {
		return r;
	}
	return bt_le_adv_update_data(ad, ad_count, NULL, 0);
}

/* Arms the work item for the next entry, or for a repetition after a failure. */
static void schedule_locked(int result)
{
	if (result != 0) {
		(void)k_work_reschedule(&adv_work, RETRY);
	} else if (set_count > 1) {
		(void)k_work_reschedule(&adv_work,
					K_USEC(sets[set_next % set_count].interval_us));
	} else {
		(void)k_work_cancel_delayable(&adv_work);
	}
}

static void adv_work_fn(struct k_work *work)
{
	int r = 0;

	ARG_UNUSED(work);

	k_mutex_lock(&ble_lock, K_FOREVER);
	if (set_count > 0 && conn == NULL) {
		if (advertising) {
			set_next++;
			r = update_locked();
		} else {
			r = start_locked();
		}
		if (r != 0) {
			LOG_DBG("advertising: %d, repeated", r);
		}
		schedule_locked(r);
	}
	k_mutex_unlock(&ble_lock);
}

int courier_port_ble_advertise(const struct courier_adv_set *in, size_t count)
{
	struct bt_data ad[AD_FIELDS_MAX];
	size_t ad_count;
	int r;

	if (count > COURIER_ADV_SETS_MAX || !ready) {
		return -EINVAL;
	}
	for (size_t i = 0; i < count; i++) {
		if (parse_ad(&in[i], ad, &ad_count) != 0 ||
		    in[i].connectable != in[0].connectable) {
			return -EINVAL;
		}
	}
	k_mutex_lock(&ble_lock, K_FOREVER);
	set_count = count;
	set_next = 0;
	if (count == 0) {
		(void)k_work_cancel_delayable(&adv_work);
		r = stop_locked();
		k_mutex_unlock(&ble_lock);
		return r;
	}
	/* `ad` of the host points into `sets` only during the calls below. */
	memcpy(sets, in, count * sizeof(sets[0]));
	r = 0;
	if (conn == NULL) {
		/* A change of parameters needs a new start, which also changes the address. A
		 * change of the data alone keeps the address: the state machine calls
		 * rotate_address when the EID changes.
		 */
		if (advertising && advertising_connectable == (sets[0].connectable != 0) &&
		    advertising_interval == sets[0].interval_us) {
			r = update_locked();
		} else {
			r = stop_locked();
			if (r == 0) {
				r = start_locked();
			}
		}
		schedule_locked(r);
	}
	k_mutex_unlock(&ble_lock);
	/* The port repeats a failed start itself. An error here would make the state machine
	 * wait 10 s and then start again.
	 */
	return 0;
}

int courier_port_ble_rotate_address(void)
{
	int r;

	k_mutex_lock(&ble_lock, K_FOREVER);
	if (advertising || conn != NULL) {
		r = -EBUSY;
	} else {
		/* The state machine stopped the advertising. The next start creates a new
		 * non-resolvable private address.
		 */
		r = 0;
	}
	k_mutex_unlock(&ble_lock);
	return r;
}

/* Index of the characteristic value in the service definition below. */
#define VALUE_ATTR 2

static ssize_t on_write(struct bt_conn *c, const struct bt_gatt_attr *attr, const void *buf,
			uint16_t len, uint16_t offset, uint8_t flags)
{
	ARG_UNUSED(attr);
	ARG_UNUSED(flags);

	if (offset != 0) {
		return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
	}
	if (c == conn) {
		courier_post_event(COURIER_RS_EV_FRAME, 0, buf, len);
	}
	return len;
}

static void on_ccc(const struct bt_gatt_attr *attr, uint16_t value)
{
	ARG_UNUSED(attr);

	if (value == BT_GATT_CCC_NOTIFY && conn != NULL) {
		courier_post_event(COURIER_RS_EV_NOTIFICATIONS_ENABLED, bt_gatt_get_mtu(conn), NULL,
				   0);
	}
}

/* The characteristic needs no encryption and no authentication (spec.md, Section 4.2).
 * OSCORE protects the messages end to end.
 */
BT_GATT_SERVICE_DEFINE(courier_service,
	BT_GATT_PRIMARY_SERVICE(&service_uuid),
	BT_GATT_CHARACTERISTIC(&transfer_uuid.uuid,
			       BT_GATT_CHRC_WRITE_WITHOUT_RESP | BT_GATT_CHRC_NOTIFY,
			       BT_GATT_PERM_WRITE, NULL, on_write, NULL),
	BT_GATT_CCC(on_ccc, BT_GATT_PERM_READ | BT_GATT_PERM_WRITE),
);

int courier_port_ble_notify(const uint8_t *frame, size_t len)
{
	struct bt_conn *c;
	int r;

	k_mutex_lock(&ble_lock, K_FOREVER);
	c = conn != NULL ? bt_conn_ref(conn) : NULL;
	k_mutex_unlock(&ble_lock);
	if (c == NULL) {
		return -ENOTCONN;
	}
	r = bt_gatt_notify(c, &courier_service.attrs[VALUE_ATTR], frame, (uint16_t)len);
	bt_conn_unref(c);
	return r;
}

int courier_port_ble_disconnect(void)
{
	struct bt_conn *c;
	int r = 0;

	k_mutex_lock(&ble_lock, K_FOREVER);
	c = conn != NULL ? bt_conn_ref(conn) : NULL;
	k_mutex_unlock(&ble_lock);
	if (c != NULL) {
		r = bt_conn_disconnect(c, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
		bt_conn_unref(c);
	}
	return r == -ENOTCONN ? 0 : r;
}

static void on_connected(struct bt_conn *c, uint8_t err)
{
	struct bt_conn_info info;

	if (err != 0 || bt_conn_get_info(c, &info) != 0 || info.role != BT_CONN_ROLE_PERIPHERAL) {
		return;
	}
	k_mutex_lock(&ble_lock, K_FOREVER);
	if (conn == NULL) {
		conn = bt_conn_ref(c);
		/* The controller stopped the connectable advertising. Advertising that is not
		 * connectable continues.
		 */
		if (advertising_connectable) {
			advertising = false;
		}
		(void)k_work_cancel_delayable(&adv_work);
		courier_post_event(COURIER_RS_EV_CONNECTED, 0, NULL, 0);
	}
	k_mutex_unlock(&ble_lock);
}

static void on_disconnected(struct bt_conn *c, uint8_t reason)
{
	ARG_UNUSED(reason);

	k_mutex_lock(&ble_lock, K_FOREVER);
	if (c == conn) {
		bt_conn_unref(conn);
		conn = NULL;
		courier_post_event(COURIER_RS_EV_DISCONNECTED, 0, NULL, 0);
	}
	k_mutex_unlock(&ble_lock);
}

/* The host has a free connection object again. A connectable start can now succeed. */
static void on_recycled(void)
{
	if (ready && !advertising) {
		(void)k_work_reschedule(&adv_work, K_NO_WAIT);
	}
}

BT_CONN_CB_DEFINE(courier_conn_cb) = {
	.connected = on_connected,
	.disconnected = on_disconnected,
	.recycled = on_recycled,
};

static void on_mtu(struct bt_conn *c, uint16_t tx, uint16_t rx)
{
	if (c == conn) {
		courier_post_event(COURIER_RS_EV_MTU_CHANGED, MIN(tx, rx), NULL, 0);
	}
}

static struct bt_gatt_cb gatt_cb = {
	.att_mtu_updated = on_mtu,
};

int courier_port_ble_init(void)
{
	if (!bt_is_ready()) {
		return -EAGAIN;
	}
	k_work_init_delayable(&adv_work, adv_work_fn);
	bt_gatt_cb_register(&gatt_cb);
	ready = true;
	return 0;
}
