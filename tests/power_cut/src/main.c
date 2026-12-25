/*
 * One life of a device between two losses of power. The process ends at the given flash byte,
 * as if the power failed. run.py starts it again with the same flash file and compares what
 * the device confirmed with what it has after the restart.
 *
 *   zephyr.exe -flash=<file> -testargs <bytes until the cut, 0 for no cut>
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/flash/flash_simulator.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>

#include <cmdline.h>
#include <posix_board_if.h>

#include <courier/courier.h>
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

static uint32_t cut_after = UINT32_MAX;
static uint32_t written;

static int on_write_byte(const struct device *dev, off_t offset, uint8_t data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(offset);
	if (written >= cut_after) {
		printk("cut\n");
		posix_exit(0);
	}
	written++;
	return data;
}

static const struct flash_simulator_cb flash_cb = {.write_byte = on_write_byte};

/* A radio without a listener. */
int courier_port_ble_init(void)
{
	return 0;
}
int courier_port_ble_advertise(const struct courier_adv_set *sets, size_t count)
{
	ARG_UNUSED(sets);
	ARG_UNUSED(count);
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

static uint32_t eid_counter(void)
{
	struct courier_rs_status s;
	int r = -1;

	/* The stack is idle: the thread of the library sleeps until its deadline. */
	for (int i = 0; i < 10 && r != 0; i++) {
		r = courier_rs_status(&s);
		k_sleep(K_MSEC(1));
	}
	return r == 0 ? s.eid_counter : UINT32_MAX;
}

static void fail(const char *what, int r)
{
	printk("fail %s %d\n", what, r);
	posix_exit(1);
}

int main(void)
{
	static uint8_t cred[COURIER_CRED_MAX];
	struct courier_status s;
	uint8_t b[4] = {0};
	uint32_t id;
	char **argv;
	int argc, r;

	native_get_test_cmd_line_args(&argc, &argv);
	if (argc > 0 && atoi(argv[0]) > 0) {
		cut_after = (uint32_t)atoi(argv[0]);
	}
	flash_simulator_set_callbacks(PARTITION_DEVICE(storage_partition), &flash_cb);

	r = courier_start(NULL, NULL);
	if (r != 0) {
		fail("start", r);
	}
	r = courier_status_get(&s);
	if (r != 0) {
		fail("status", r);
	}
	printk("boot identity %d bindings %u\n", s.has_identity, s.bindings);
	if (!s.has_identity) {
		r = courier_identity_create("cut", NULL);
		if (r != 0) {
			fail("identity", r);
		}
	}
	r = courier_credential_get(cred, sizeof(cred));
	if (r < 0) {
		fail("credential", r);
	}
	printk("credential ");
	for (int i = 0; i < r; i++) {
		printk("%02x", cred[i]);
	}
	printk("\n");
	if (s.bindings == 0) {
		r = courier_bind(SERVER_NAME, cred_r, sizeof(cred_r));
		if (r != 0) {
			fail("bind", r);
		}
	}
	printk("bound\n");
	r = courier_data_load(1, b, sizeof(b));
	if (r != sizeof(b) && r != -ENOENT) {
		fail("data", r);
	}
	printk("data %u\n", sys_get_be32(b));

	/* Two messages with a lifetime of 72 h, then 2 h of operation. */
	for (int i = 0; i < 2; i++) {
		r = courier_send(0, COURIER_CODE_POST, "x", COURIER_FORMAT_NONE, b, 4, 0, &id);
		if (r != 0 && r != -ENOSPC) {
			fail("send", r);
		}
		printk(r == 0 ? "sent %u\n" : "full\n", id);
	}
	for (int i = 0; i < 16; i++) {
		printk("counter %u\n", eid_counter());
		sys_put_be32(sys_get_be32(b) + 1, b);
		r = courier_data_store(1, b, sizeof(b));
		if (r != 0) {
			fail("data store", r);
		}
		printk("stored %u\n", sys_get_be32(b));
		k_sleep(K_SECONDS(450));
	}
	/* The number of free places in the queue. */
	for (r = 0; courier_send(0, COURIER_CODE_POST, "x", COURIER_FORMAT_NONE, b, 4, 1, &id) == 0;) {
		r++;
	}
	printk("free %d\n", r);
	printk("written %u\n", written);
	posix_exit(0);
	return 0;
}
