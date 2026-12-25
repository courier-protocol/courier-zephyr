/*
 * Measures the stack of the Courier thread on a Cortex-M33 in QEMU. The radio is the console:
 * one line per operation, binary values in hex. run.py connects it to the gateway and server of
 * crates/courier-zephyr/examples/peer.rs.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include <courier/courier.h>
#include <courier/courier_rs.h>
#include <courier/firmware.h>

#define LINE_MAX_LEN 640

static const struct device *const uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
/* A unit of a blob has 18 frames. */
K_MSGQ_DEFINE(lines, LINE_MAX_LEN, 24, 4);
static K_MUTEX_DEFINE(out_lock);

static void print_hex(const char *word, const uint8_t *data, size_t len)
{
	k_mutex_lock(&out_lock, K_FOREVER);
	printk("@%s ", word);
	for (size_t i = 0; i < len; i++) {
		printk("%02x", data[i]);
	}
	printk("\n");
	k_mutex_unlock(&out_lock);
}

static void on_uart(const struct device *dev, void *user)
{
	static char line[LINE_MAX_LEN];
	static size_t pos;
	uint8_t c;

	ARG_UNUSED(user);
	uart_irq_update(dev);
	while (uart_irq_rx_ready(dev)) {
		while (uart_fifo_read(dev, &c, 1) == 1) {
			if (c == '\n') {
				line[pos] = '\0';
				pos = 0;
				(void)k_msgq_put(&lines, line, K_NO_WAIT);
			} else if (pos < sizeof(line) - 1) {
				line[pos++] = (char)c;
			}
		}
	}
}

int courier_port_ble_init(void)
{
	return 0;
}

int courier_port_ble_advertise(const struct courier_adv_set *sets, size_t count)
{
	if (count == 0) {
		printk("@silent\n");
	} else {
		print_hex(sets[0].connectable ? "adv1" : "adv0", sets[0].data, sets[0].len);
	}
	return 0;
}

int courier_port_ble_rotate_address(void)
{
	printk("@rotate\n");
	return 0;
}

int courier_port_ble_notify(const uint8_t *frame, size_t len)
{
	print_hex("notify", frame, len);
	return 0;
}

int courier_port_ble_disconnect(void)
{
	printk("@disconnect\n");
	return 0;
}

/* The part of a device management: two slots in the simulated flash, no bootloader. */
static struct courier_fw_trust trust;

int courier_port_fw_trust(struct courier_fw_trust *out)
{
	*out = trust;
	return trust.author_key_count == 0 ? -ENOENT : 0;
}

uint32_t courier_port_fw_image_max(void)
{
	return PARTITION_SIZE(slot1_partition);
}

static int slot(uint8_t number, uint32_t offset, void *buf, size_t len, bool write)
{
	const struct flash_area *area;
	int r = flash_area_open(number == 0 ? PARTITION_ID(slot0_partition)
					    : PARTITION_ID(slot1_partition), &area);

	if (r == 0) {
		r = write ? flash_area_write(area, offset, buf, len)
			  : flash_area_read(area, offset, buf, len);
		flash_area_close(area);
	}
	return r;
}

int courier_port_fw_read(uint8_t number, uint32_t offset, uint8_t *buf, size_t len)
{
	return slot(number, offset, buf, len, false);
}

int courier_port_fw_write(uint32_t offset, const uint8_t *data, size_t len)
{
	uint8_t line[16];
	size_t whole = ROUND_DOWN(len, sizeof(line));
	int r = slot(1, offset, (void *)data, whole, true);

	if (r == 0 && whole < len) {
		memset(line, 0xff, sizeof(line));
		memcpy(line, data + whole, len - whole);
		r = slot(1, offset + whole, line, sizeof(line), true);
	}
	return r;
}

void courier_port_fw_install(const struct courier_fw_manifest *manifest, uint8_t image_ok)
{
	printk("@install %u %u\n", (unsigned int)manifest->sequence, image_ok);
}

void courier_port_fw_restore_previous(void)
{
}

static void report(const struct k_thread *thread, void *step)
{
	size_t unused = 0;

	if (k_thread_stack_space_get(thread, &unused) == 0) {
		printk("@stack %s %s %u of %u\n", (const char *)step,
		       k_thread_name_get((k_tid_t)thread),
		       (unsigned int)(thread->stack_info.size - unused),
		       (unsigned int)thread->stack_info.size);
	}
}

static void measure(const char *step)
{
	k_mutex_lock(&out_lock, K_FOREVER);
	k_thread_foreach_unlocked(report, (void *)step);
	k_mutex_unlock(&out_lock);
}

static uint32_t on_freshness(const struct courier_request *request, void *user)
{
	ARG_UNUSED(user);
	return request->code == COURIER_CODE_GET ? 0 : COURIER_FRESH_ACTION_S;
}

static void on_request(const struct courier_request *request, struct courier_response *response,
		       void *user)
{
	ARG_UNUSED(user);
	response->code = request->code == COURIER_CODE_GET ? COURIER_CODE_CONTENT
							   : COURIER_CODE_CHANGED;
	response->payload[0] = 'x';
	response->payload_len = 1;
}

static void on_uplink_done(uint32_t id, enum courier_uplink_status status, uint8_t code,
			   const uint8_t *payload, size_t payload_len, void *user)
{
	ARG_UNUSED(payload);
	ARG_UNUSED(payload_len);
	ARG_UNUSED(user);
	printk("@done %u %u %u\n", id, status, code);
}

static const struct courier_callbacks callbacks = {
	.freshness = on_freshness,
	.request = on_request,
	.uplink_done = on_uplink_done,
};

static int handle(char *line)
{
	static uint8_t data[LINE_MAX_LEN / 2];
	char *arg = strchr(line, ' ');
	size_t n = 0;

	if (arg != NULL) {
		*arg++ = '\0';
	}
	if (strcmp(line, "connect") == 0) {
		courier_post_event(COURIER_RS_EV_CONNECTED, 0, NULL, 0);
		courier_post_event(COURIER_RS_EV_NOTIFICATIONS_ENABLED, 247, NULL, 0);
	} else if (strcmp(line, "disconnected") == 0) {
		courier_post_event(COURIER_RS_EV_DISCONNECTED, 0, NULL, 0);
	} else if (strcmp(line, "frame") == 0 && arg != NULL) {
		n = hex2bin(arg, strlen(arg), data, sizeof(data));
		courier_post_event(COURIER_RS_EV_FRAME, 0, data, n);
	} else if (strcmp(line, "bind") == 0 && arg != NULL) {
		char *cred = strchr(arg, ' ');

		if (cred == NULL) {
			return -EINVAL;
		}
		*cred++ = '\0';
		n = hex2bin(cred, strlen(cred), data, sizeof(data));
		return courier_bind(arg, data, n);
	} else if (strcmp(line, "trust") == 0 && arg != NULL) {
		memset(trust.vendor_id, 1, sizeof(trust.vendor_id));
		memset(trust.class_id, 2, sizeof(trust.class_id));
		trust.author_key_count = hex2bin(arg, strlen(arg), trust.author_keys[0], 65) == 65;
	} else if (strcmp(line, "send") == 0) {
		/* 300 bytes: more than one frame. */
		static const uint8_t payload[300];

		return courier_send(0, COURIER_CODE_POST, "temp", COURIER_FORMAT_OCTETS, payload,
				    sizeof(payload), 0, NULL);
	} else if (strcmp(line, "measure") == 0 && arg != NULL) {
		measure(arg);
	} else {
		return -EINVAL;
	}
	return 0;
}

int main(void)
{
	static char line[LINE_MAX_LEN];
	uint8_t cred[COURIER_CRED_MAX];
	int r = courier_start(&callbacks, NULL);

	printk("@start %d\n", r);
	measure("start");
	r = courier_identity_create("qemu-1", NULL);
	printk("@identity %d\n", r);
	measure("identity");
	r = courier_credential_get(cred, sizeof(cred));
	if (r > 0) {
		print_hex("credential", cred, (size_t)r);
	}
	uart_irq_callback_user_data_set(uart, on_uart, NULL);
	uart_irq_rx_enable(uart);
	printk("@ready\n");
	for (;;) {
		(void)k_msgq_get(&lines, line, K_FOREVER);
		r = handle(line);
		if (r != 0) {
			printk("@error %s %d\n", line, r);
		}
	}
	return 0;
}
