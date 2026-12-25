/*
 * Courier port: persistent records on NVS (Non-Volatile Storage of Zephyr).
 *
 * Mapping. One record of the stack is one NVS entry. The NVS ID is (area << 12) | id. An entry
 * holds a CRC-32 and the record. The CRC covers the NVS ID and the record.
 *
 * Atomic replacement. NVS writes the data first and the allocation table entry (ATE) last.
 * After a loss of power the lookup finds the newest valid ATE: the old record or the new
 * record. nvs_write returns after the flash driver has written the ATE. The unit that must be
 * written as a whole is one write block of the memory (RRAM of the nRF54L15: 16 bytes, one ATE).
 *
 * Damaged records. NVS protects an ATE with 8 bits only. The CRC-32 of the port finds a torn
 * ATE that passes this check, and every other change of the data. Such a record is an error.
 * It is never a missing record and never an older record, because the stack must not take lost
 * state for fresh state. An ATE that later becomes invalid makes NVS return the record before
 * it. The port cannot detect that case.
 *
 * Deleted keys. NVS erases a sector after it collected it. Until then the bytes of a replaced or
 * removed record stay in the memory.
 *
 * Why not ZMS. In Zephyr up to 4.5.1 ZMS loses entries or later writes if the power fails while
 * it changes the sector on a memory without erase, such as the RRAM of the nRF54L15
 * (zephyrproject-rtos/zephyr issue 121616). A lost index reservation makes the stack use a key
 * and nonce twice. An earlier version of this port used ZMS and failed the tests in
 * tests/storage.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>

/* Zephyr up to 4.3, and the nRF Connect SDK 3.3, have the older place and names. */
#if __has_include(<zephyr/kvss/nvs.h>)
#include <zephyr/kvss/nvs.h>
#else
#include <zephyr/fs/nvs.h>
#endif
#ifndef PARTITION_DEVICE
#define PARTITION_EXISTS FIXED_PARTITION_EXISTS
#define PARTITION_DEVICE FIXED_PARTITION_DEVICE
#define PARTITION_OFFSET FIXED_PARTITION_OFFSET
#define PARTITION_SIZE   FIXED_PARTITION_SIZE
#endif

#include <courier/courier_rs.h>

LOG_MODULE_DECLARE(courier, CONFIG_COURIER_LOG_LEVEL);

/* The partition belongs to this port alone. A second NVS instance on it, for example the
 * settings subsystem of Zephyr, has its own write position. Both instances then overwrite each
 * other, and a record that this port confirmed is old or gone after the next start.
 */
#if DT_NODE_EXISTS(DT_NODELABEL(courier_partition))
#define STORAGE courier_partition
#else
#define STORAGE storage_partition
#endif

/* Largest record of the stack: an uplink body of 1152 bytes plus its header. */
#define RECORD_MAX 1280
#define CRC_LEN    4
#define ID_BITS    12

BUILD_ASSERT(PARTITION_EXISTS(STORAGE),
	     "Courier needs the devicetree node courier_partition or storage_partition");
#if defined(CONFIG_SETTINGS_NVS) || defined(CONFIG_SETTINGS_ZMS) || defined(CONFIG_SETTINGS_FCB)
/* The same choice as in subsys/settings/src/settings_nvs.c. */
#if DT_HAS_CHOSEN(zephyr_settings_partition)
#define SETTINGS_NODE DT_CHOSEN(zephyr_settings_partition)
#else
#define SETTINGS_NODE DT_NODELABEL(storage_partition)
#endif
BUILD_ASSERT(!DT_SAME_NODE(SETTINGS_NODE, DT_NODELABEL(STORAGE)),
	     "Courier and the settings subsystem use the same partition. Add a devicetree "
	     "partition with the node label courier_partition for Courier, see docs/porting.md.");
#endif
/* With throttling the RRAM driver of Zephyr 4.4 returns from flash_write before it commits the
 * write buffer (soc_flash_nrf_rram.c: commit_changes gets the length 0).
 */
BUILD_ASSERT(!IS_ENABLED(CONFIG_SOC_FLASH_NRF_THROTTLING),
	     "a write must be durable when flash_write returns");

static struct nvs_fs fs;
/* Used only by the Courier thread. One byte more than the largest entry, to detect a longer one. */
static uint8_t scratch[CRC_LEN + RECORD_MAX + 1];

static int nvs_id(uint8_t area, uint32_t id, uint16_t *out)
{
	/* 0xffff is reserved by NVS. Area 15 is therefore excluded. */
	if (area == 0 || area >= 15 || id >= BIT(ID_BITS)) {
		return -EINVAL;
	}
	*out = (uint16_t)((area << ID_BITS) | id);
	return 0;
}

static uint32_t record_crc(uint16_t nid, size_t len)
{
	uint8_t head[2];

	sys_put_le16(nid, head);
	return crc32_ieee_update(crc32_ieee(head, sizeof(head)), &scratch[CRC_LEN], len);
}

int courier_port_storage_init(void)
{
	struct flash_pages_info page;
	int r;

	memset(&fs, 0, sizeof(fs));
	fs.flash_device = PARTITION_DEVICE(STORAGE);
	if (!device_is_ready(fs.flash_device)) {
		return -ENODEV;
	}
	fs.offset = PARTITION_OFFSET(STORAGE);
	r = flash_get_page_info_by_offs(fs.flash_device, fs.offset, &page);
	if (r != 0) {
		return r;
	}
	fs.sector_size = page.size;
	fs.sector_count = PARTITION_SIZE(STORAGE) / page.size;
	r = nvs_mount(&fs);
	if (r != 0) {
		return r;
	}
	LOG_INF("storage: %u sectors of %u bytes", fs.sector_count, fs.sector_size);
	return 0;
}

int courier_port_storage_load(uint8_t area, uint32_t id, uint8_t *buf, size_t cap, size_t *len)
{
	uint16_t nid;
	ssize_t n;
	int r = 0;

	if (nvs_id(area, id, &nid) != 0 || len == NULL) {
		return -EINVAL;
	}
	/* Returns the length of the entry, which can exceed the buffer. */
	n = nvs_read(&fs, nid, scratch, sizeof(scratch));
	if (n == -ENOENT) {
		return 1;
	}
	if (n < 0) {
		r = (int)n;
	} else if (n < CRC_LEN || n > CRC_LEN + RECORD_MAX ||
		   sys_get_le32(scratch) != record_crc(nid, (size_t)n - CRC_LEN)) {
		LOG_ERR("record %04x is damaged", nid);
		r = -EIO;
	} else if ((size_t)n - CRC_LEN > cap) {
		r = -ENOSPC;
	} else {
		*len = (size_t)n - CRC_LEN;
		if (*len > 0) {
			memcpy(buf, &scratch[CRC_LEN], *len);
		}
	}
	/* Records can hold key material. */
	memset(scratch, 0, sizeof(scratch));
	return r;
}

int courier_port_storage_store(uint8_t area, uint32_t id, const uint8_t *data, size_t len)
{
	uint16_t nid;
	ssize_t n;

	if (nvs_id(area, id, &nid) != 0 || len > RECORD_MAX) {
		return -EINVAL;
	}
	if (len > 0) {
		memcpy(&scratch[CRC_LEN], data, len);
	}
	sys_put_le32(record_crc(nid, len), scratch);
	/* NVS does not write an equal entry again. */
	n = nvs_write(&fs, nid, scratch, CRC_LEN + len);
	memset(scratch, 0, sizeof(scratch));
	return n < 0 ? (int)n : 0;
}

int courier_port_storage_remove(uint8_t area, uint32_t id)
{
	uint16_t nid;

	if (nvs_id(area, id, &nid) != 0) {
		return -EINVAL;
	}
	/* NVS writes nothing if the entry does not exist. */
	return nvs_delete(&fs, nid);
}
