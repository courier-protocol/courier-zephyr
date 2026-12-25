/* See fake_hci.h. SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>

#include <zephyr/bluetooth/buf.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/drivers/bluetooth.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>

#include "fake_hci.h"

#define DT_DRV_COMPAT courier_test_hci

#define HANDLE  0x0001
#define ACL_MAX 251
#define ATT_CID 4

struct pdu {
	uint16_t len;
	uint8_t data[ACL_MAX];
};
K_MSGQ_DEFINE(from_device, sizeof(struct pdu), 32, 4);

struct fake_adv fake_adv;
static const struct device *const hci = DEVICE_DT_INST_GET(0);
static unsigned int fail_starts;
static uint8_t fail_status;
static bool connected;
static uint32_t random_state = 1;

static uint8_t *event(struct net_buf **buf, uint8_t evt, uint8_t len)
{
	struct bt_hci_evt_hdr *hdr;
	uint8_t *p;

	*buf = bt_buf_get_evt(evt, false, K_FOREVER);
	hdr = net_buf_add(*buf, sizeof(*hdr));
	hdr->evt = evt;
	hdr->len = len;
	p = net_buf_add(*buf, len);
	memset(p, 0, len);
	return p;
}

/* Command Complete with `len` zero bytes of return parameters. Byte 0 is the status. */
static uint8_t *complete(struct net_buf **buf, uint16_t opcode, uint8_t len)
{
	struct bt_hci_evt_cmd_complete *cc =
		(void *)event(buf, BT_HCI_EVT_CMD_COMPLETE, sizeof(*cc) + len);

	cc->ncmd = 1;
	cc->opcode = sys_cpu_to_le16(opcode);
	return (uint8_t *)cc + sizeof(*cc);
}

static void disconnected(uint8_t reason)
{
	struct bt_hci_evt_disconn_complete *dc;
	struct net_buf *buf;

	connected = false;
	dc = (void *)event(&buf, BT_HCI_EVT_DISCONN_COMPLETE, sizeof(*dc));
	dc->handle = sys_cpu_to_le16(HANDLE);
	dc->reason = reason;
	bt_hci_recv(hci, buf);
}

static void command(uint16_t opcode, const uint8_t *p)
{
	struct net_buf *buf;
	uint8_t *rp;

	switch (opcode) {
	case BT_HCI_OP_READ_LOCAL_VERSION_INFO:
		rp = complete(&buf, opcode, sizeof(struct bt_hci_rp_read_local_version_info));
		((struct bt_hci_rp_read_local_version_info *)rp)->hci_version =
			BT_HCI_VERSION_5_0;
		break;
	case BT_HCI_OP_READ_SUPPORTED_COMMANDS:
		rp = complete(&buf, opcode, sizeof(struct bt_hci_rp_read_supported_commands));
		/* LE Rand and LE Encrypt. */
		((struct bt_hci_rp_read_supported_commands *)rp)->commands[27] = 0xc0;
		break;
	case BT_HCI_OP_READ_LOCAL_FEATURES:
		rp = complete(&buf, opcode, sizeof(struct bt_hci_rp_read_local_features));
		/* LE, no BR/EDR. */
		((struct bt_hci_rp_read_local_features *)rp)->features[4] = 0x60;
		break;
	case BT_HCI_OP_READ_BD_ADDR: {
		static const uint8_t addr[6] = {0x01, 0x02, 0x03, 0x04, 0x05, 0xf6};

		rp = complete(&buf, opcode, 1 + sizeof(addr));
		memcpy(&rp[1], addr, sizeof(addr));
		break;
	}
	case BT_HCI_OP_LE_READ_LOCAL_FEATURES:
		(void)complete(&buf, opcode, sizeof(struct bt_hci_rp_le_read_local_features));
		break;
	case BT_HCI_OP_LE_READ_SUPP_STATES:
		rp = complete(&buf, opcode, sizeof(struct bt_hci_rp_le_read_supp_states));
		memset(&rp[1], 0xff, sizeof(struct bt_hci_rp_le_read_supp_states) - 1);
		break;
	case BT_HCI_OP_LE_READ_BUFFER_SIZE: {
		struct bt_hci_rp_le_read_buffer_size *r;

		r = (void *)complete(&buf, opcode, sizeof(*r));
		r->le_max_len = sys_cpu_to_le16(ACL_MAX);
		r->le_max_num = 4;
		break;
	}
	case BT_HCI_OP_LE_RAND:
		rp = complete(&buf, opcode, sizeof(struct bt_hci_rp_le_rand));
		/* xorshift32: different values, repeatable. */
		for (int i = 1; i <= 8; i++) {
			random_state ^= random_state << 13;
			random_state ^= random_state >> 17;
			random_state ^= random_state << 5;
			rp[i] = (uint8_t)random_state;
		}
		break;
	case BT_HCI_OP_LE_SET_RANDOM_ADDRESS:
		memcpy(fake_adv.address, p, 6);
		(void)complete(&buf, opcode, 1);
		break;
	case BT_HCI_OP_LE_SET_ADV_PARAM: {
		const struct bt_hci_cp_le_set_adv_param *cp = (const void *)p;

		fake_adv.interval_min = sys_le16_to_cpu(cp->min_interval);
		fake_adv.interval_max = sys_le16_to_cpu(cp->max_interval);
		fake_adv.type = cp->type;
		fake_adv.own_addr_type = cp->own_addr_type;
		rp = complete(&buf, opcode, 1);
		/* The controller does not permit this command while it advertises. */
		rp[0] = fake_adv.enabled ? BT_HCI_ERR_CMD_DISALLOWED : 0;
		break;
	}
	case BT_HCI_OP_LE_SET_ADV_DATA:
		fake_adv.len = MIN(p[0], sizeof(fake_adv.data));
		memcpy(fake_adv.data, &p[1], sizeof(fake_adv.data));
		fake_adv.updates++;
		(void)complete(&buf, opcode, 1);
		break;
	case BT_HCI_OP_LE_SET_ADV_ENABLE:
		rp = complete(&buf, opcode, 1);
		if (p[0] != 0 && fail_starts > 0) {
			fail_starts--;
			rp[0] = fail_status;
			break;
		}
		fake_adv.starts += p[0] != 0 && !fake_adv.enabled;
		fake_adv.stops += p[0] == 0 && fake_adv.enabled;
		fake_adv.enabled = p[0] != 0;
		break;
	case BT_HCI_OP_DISCONNECT: {
		struct bt_hci_evt_cmd_status *cs;

		cs = (void *)event(&buf, BT_HCI_EVT_CMD_STATUS, sizeof(*cs));
		cs->ncmd = 1;
		cs->opcode = sys_cpu_to_le16(opcode);
		bt_hci_recv(hci, buf);
		if (connected) {
			disconnected(BT_HCI_ERR_LOCALHOST_TERM_CONN);
		}
		return;
	}
	case BT_HCI_OP_RESET:
	case BT_HCI_OP_SET_EVENT_MASK:
	case BT_HCI_OP_LE_SET_EVENT_MASK:
	case BT_HCI_OP_LE_SET_SCAN_RSP_DATA:
		(void)complete(&buf, opcode, 1);
		break;
	default:
		printk("fake_hci: unknown command 0x%04x\n", opcode);
		rp = complete(&buf, opcode, 1);
		rp[0] = BT_HCI_ERR_UNKNOWN_CMD;
		break;
	}
	bt_hci_recv(hci, buf);
}

static void acl(struct net_buf *buf)
{
	struct bt_hci_evt_num_completed_packets *nc;
	struct net_buf *evt;
	static struct pdu pdu;

	/* ACL header (4 bytes) and L2CAP header (4 bytes). The tests use PDUs of one fragment. */
	if (buf->len >= 8 && sys_get_le16(&buf->data[6]) == ATT_CID) {
		pdu.len = MIN(buf->len - 8, sizeof(pdu.data));
		memcpy(pdu.data, &buf->data[8], pdu.len);
		if (k_msgq_put(&from_device, &pdu, K_NO_WAIT) != 0) {
			printk("fake_hci: PDU dropped\n");
		}
	}
	nc = (void *)event(&evt, BT_HCI_EVT_NUM_COMPLETED_PACKETS,
			   sizeof(*nc) + sizeof(struct bt_hci_handle_count));
	nc->num_handles = 1;
	nc->h[0].handle = sys_cpu_to_le16(HANDLE);
	nc->h[0].count = sys_cpu_to_le16(1);
	bt_hci_recv(hci, evt);
}

static int fake_open(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 0;
}

static int fake_send(const struct device *dev, struct net_buf *buf)
{
	uint8_t type = net_buf_pull_u8(buf);

	ARG_UNUSED(dev);
	if (type == BT_HCI_H4_CMD) {
		struct bt_hci_cmd_hdr *hdr = net_buf_pull_mem(buf, sizeof(*hdr));

		command(sys_le16_to_cpu(hdr->opcode), buf->data);
	} else if (type == BT_HCI_H4_ACL) {
		acl(buf);
	}
	net_buf_unref(buf);
	return 0;
}

static DEVICE_API(bt_hci, fake_api) = {
	.open = fake_open,
	.send = fake_send,
};

static struct bt_hci_driver_data fake_data;
static const struct bt_hci_driver_config fake_config = BT_DT_HCI_DRIVER_CONFIG_INST_GET(0);

DEVICE_DT_INST_DEFINE(0, NULL, NULL, &fake_data, &fake_config, POST_KERNEL,
		      CONFIG_KERNEL_INIT_PRIORITY_DEVICE, &fake_api);

void fake_hci_fail_starts(unsigned int n, uint8_t status)
{
	fail_status = status;
	fail_starts = n;
}

void fake_hci_connect(void)
{
	struct bt_hci_evt_le_conn_complete *cc;
	struct net_buf *buf;
	uint8_t *p = event(&buf, BT_HCI_EVT_LE_META_EVENT, 1 + sizeof(*cc));

	fake_adv.enabled = false;
	connected = true;
	k_msgq_purge(&from_device);
	p[0] = BT_HCI_EVT_LE_CONN_COMPLETE;
	cc = (void *)&p[1];
	cc->handle = sys_cpu_to_le16(HANDLE);
	cc->role = BT_HCI_ROLE_PERIPHERAL;
	cc->peer_addr.type = BT_ADDR_LE_RANDOM;
	memset(cc->peer_addr.a.val, 0xc5, sizeof(cc->peer_addr.a.val));
	cc->interval = sys_cpu_to_le16(24);
	cc->supv_timeout = sys_cpu_to_le16(400);
	bt_hci_recv(hci, buf);
}

void fake_hci_disconnect(void)
{
	disconnected(BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

bool fake_hci_connected(void)
{
	return connected;
}

void fake_hci_att_send(const uint8_t *pdu, size_t len)
{
	struct net_buf *buf = bt_buf_get_rx(BT_BUF_ACL_IN, K_FOREVER);

	/* First fragment, handle, lengths, channel. */
	net_buf_add_le16(buf, HANDLE | (0x2 << 12));
	net_buf_add_le16(buf, (uint16_t)(len + 4));
	net_buf_add_le16(buf, (uint16_t)len);
	net_buf_add_le16(buf, ATT_CID);
	net_buf_add_mem(buf, pdu, len);
	bt_hci_recv(hci, buf);
}

int fake_hci_att_receive(uint8_t *out, size_t cap, int timeout_ms)
{
	static struct pdu pdu;

	if (k_msgq_get(&from_device, &pdu, K_MSEC(timeout_ms)) != 0) {
		return -EAGAIN;
	}
	memcpy(out, pdu.data, MIN(cap, pdu.len));
	return pdu.len;
}
