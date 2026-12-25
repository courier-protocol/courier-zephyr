/*
 * Tests of the storage port: contract of the records, restart, and loss of power at every written
 * byte.
 *
 * Loss of power. A callback of the flash simulator counts the written bytes. After the byte
 * `cut_after` the memory takes no more bytes. The code under test does not see that, as a CPU
 * without power does not. The test then mounts the storage again from the bytes in the memory.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/flash/flash_simulator.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#include <courier/courier_rs.h>

LOG_MODULE_REGISTER(courier, CONFIG_COURIER_LOG_LEVEL);

/* The same choice as in the port. */
#if DT_NODE_EXISTS(DT_NODELABEL(courier_partition))
#define PART courier_partition
#else
#define PART storage_partition
#endif
#define PART_SIZE PARTITION_SIZE(PART)
#define NEVER     UINT32_MAX
#define RECORD    1280

static const struct device *const flash = PARTITION_DEVICE(PART);
static uint8_t *part;                /* the partition in the memory of the simulator */
static uint8_t snapshot[PART_SIZE];
static uint8_t buf[RECORD], want[RECORD];

static uint32_t written;             /* bytes since power_on() */
static uint32_t cut_after = NEVER;   /* the memory takes this number of bytes */

static int on_write_byte(const struct device *dev, off_t offset, uint8_t data)
{
	ARG_UNUSED(dev);
	if (written >= cut_after) {
		size_t size;
		const uint8_t *mem = flash_simulator_get_memory(flash, &size);

		return mem[offset]; /* unchanged */
	}
	written++;
	return data;
}

/* Erase of a memory with explicit erase. A cut leaves a part of the unit erased. */
static int on_erase_unit(const struct device *dev, off_t offset)
{
	const struct flash_simulator_params *p = flash_simulator_get_params(dev);
	size_t size;
	uint8_t *mem = flash_simulator_get_memory(flash, &size);

	for (size_t i = 0; i < p->erase_unit; i++) {
		if (written >= cut_after) {
			return 0;
		}
		written++;
		mem[offset + i] = 0xff;
	}
	return 0;
}

static const struct flash_simulator_cb callbacks = {
	.write_byte = on_write_byte,
	.erase_unit = on_erase_unit,
};

static int restart(void)
{
	cut_after = NEVER;
	written = 0;
	return courier_port_storage_init();
}

static void *setup(void)
{
	size_t size;
	uint8_t *mem = flash_simulator_get_memory(flash, &size);

	zassert_true(PARTITION_OFFSET(PART) + PART_SIZE <= size);
	part = mem + PARTITION_OFFSET(PART);
	flash_simulator_set_callbacks(flash, &callbacks);
	return NULL;
}

static void before(void *f)
{
	ARG_UNUSED(f);
	memset(part, 0xff, PART_SIZE);
	zassert_ok(restart());
}

/* Content of version `v` of a record. The length depends on the record and the version. */
static size_t content(uint8_t area, uint32_t id, uint32_t v, size_t max, uint8_t *out)
{
	uint32_t x = (area * 7919U) ^ (id * 104729U) ^ (v * 2654435761U);
	size_t len = 4 + (x >> 7) % (max - 3);

	for (size_t i = 0; i < len; i++) {
		x = x * 1664525U + 1013904223U;
		out[i] = (uint8_t)(x >> 24);
	}
	memcpy(out, &v, 4);
	return len;
}

/* Version of the stored record, 0 if it does not exist. Fails on any other content. */
static uint32_t version_of(uint8_t area, uint32_t id, size_t max)
{
	size_t len = 0;
	uint32_t v;
	int r = courier_port_storage_load(area, id, buf, sizeof(buf), &len);

	if (r == 1) {
		return 0;
	}
	zassert_ok(r, "area %u id %u: %d", area, id, r);
	zassert_true(len >= 4);
	memcpy(&v, buf, 4);
	zassert_equal(content(area, id, v, max, want), len, "area %u id %u: length %u, version %u",
		      area, id, (unsigned int)len, v);
	zassert_mem_equal(buf, want, len);
	return v;
}

static int put(uint8_t area, uint32_t id, uint32_t v, size_t max)
{
	size_t len = content(area, id, v, max, want);

	return courier_port_storage_store(area, id, want, len);
}

ZTEST(storage, test_contract)
{
	size_t len = 99;

	zassert_equal(courier_port_storage_load(1, 0, buf, sizeof(buf), &len), 1, "missing");
	zassert_ok(courier_port_storage_remove(1, 0), "removing a missing record is no error");

	zassert_ok(courier_port_storage_store(1, 0, NULL, 0));
	zassert_ok(courier_port_storage_load(1, 0, buf, sizeof(buf), &len));
	zassert_equal(len, 0, "an empty record exists");

	zassert_ok(courier_port_storage_store(1, 0, (const uint8_t *)"abc", 3));
	zassert_ok(courier_port_storage_store(2, 0, (const uint8_t *)"other area", 10));
	zassert_ok(courier_port_storage_store(1, 0x0fff, (const uint8_t *)"last id", 7));
	zassert_ok(courier_port_storage_load(1, 0, buf, 3, &len));
	zassert_equal(len, 3);
	zassert_mem_equal(buf, "abc", 3);
	zassert_equal(courier_port_storage_load(1, 0, buf, 2, &len), -ENOSPC, "small buffer");

	memset(want, 0x5a, sizeof(want));
	zassert_ok(courier_port_storage_store(6, 1, want, RECORD), "largest record");
	zassert_ok(courier_port_storage_load(6, 1, buf, sizeof(buf), &len));
	zassert_equal(len, RECORD);
	zassert_mem_equal(buf, want, RECORD);

	zassert_equal(courier_port_storage_store(6, 1, want, RECORD + 1), -EINVAL);
	zassert_equal(courier_port_storage_store(0, 1, want, 1), -EINVAL, "area 0");
	zassert_equal(courier_port_storage_store(15, 0xfff, want, 1), -EINVAL, "reserved by NVS");
	zassert_equal(courier_port_storage_store(1, 0x1000, want, 1), -EINVAL, "large id");
	zassert_equal(courier_port_storage_load(1, 0x1000, buf, 1, &len), -EINVAL);
	zassert_equal(courier_port_storage_remove(1, 0x1000), -EINVAL);

	zassert_ok(courier_port_storage_remove(1, 0));
	zassert_equal(courier_port_storage_load(1, 0, buf, sizeof(buf), &len), 1);
	zassert_ok(courier_port_storage_load(2, 0, buf, sizeof(buf), &len));
	zassert_equal(len, 10);
}

ZTEST(storage, test_restart_keeps_records)
{
	for (uint32_t id = 0; id < 20; id++) {
		zassert_ok(put(4, id, id + 1, 300));
	}
	zassert_ok(courier_port_storage_remove(4, 7));
	for (int i = 0; i < 3; i++) {
		zassert_ok(restart());
		for (uint32_t id = 0; id < 20; id++) {
			zassert_equal(version_of(4, id, 300), id == 7 ? 0 : id + 1);
		}
	}
}

#ifdef CONFIG_SETTINGS
/* Review finding: the settings subsystem shared the partition and rolled confirmed records
 * back. The build now refuses a shared partition (scripts/test-all.sh checks that). This test runs
 * with a partition of its own for Courier: writes of the settings do not change a record.
 */
ZTEST(storage, test_settings_do_not_change_records)
{
	zassert_ok(settings_subsys_init());
	for (uint32_t life = 1; life <= 6; life++) {
		zassert_ok(put(4, 1, life, 300));
		zassert_ok(settings_save_one("test/value", &life, sizeof(life)));
		zassert_ok(restart());
		zassert_equal(version_of(4, 1, 300), life, "life %u", life);
	}
}
#endif

ZTEST(storage, test_equal_write_changes_nothing)
{
	zassert_ok(put(3, 0, 1, 200));
	written = 0;
	zassert_ok(put(3, 0, 1, 200));
	zassert_ok(courier_port_storage_remove(3, 1));
	zassert_equal(written, 0);
}

/* A record with a changed byte is an error. It is not a missing record. */
ZTEST(storage, test_damaged_record_is_an_error)
{
	static const uint8_t secret[] = "a record of more than eight bytes";
	size_t len, hits = 0;

	zassert_ok(courier_port_storage_store(4, 0, secret, sizeof(secret)));
	for (size_t i = 0; i + sizeof(secret) <= PART_SIZE; i++) {
		if (memcmp(&part[i], secret, sizeof(secret)) == 0) {
			part[i + 5] ^= 0x10;
			hits++;
		}
	}
	zassert_equal(hits, 1);
	zassert_true(courier_port_storage_load(4, 0, buf, sizeof(buf), &len) < 0);
	zassert_ok(restart());
	zassert_true(courier_port_storage_load(4, 0, buf, sizeof(buf), &len) < 0);
}

/* A full storage refuses a new record and keeps the others. Removing makes room. */
ZTEST(storage, test_full)
{
	uint32_t n = 0;
	int r = 0;

	memset(want, 0x33, sizeof(want));
	for (; n < 100; n++) {
		r = courier_port_storage_store(6, n, want, 1168);
		if (r != 0) {
			break;
		}
	}
	TC_PRINT("records of 1168 bytes in %u bytes: %u, then %d\n", (unsigned int)PART_SIZE, n, r);
	zassert_equal(r, -ENOSPC);
	zassert_ok(restart());
	for (uint32_t i = 0; i < n; i++) {
		size_t len;

		zassert_ok(courier_port_storage_load(6, i, buf, sizeof(buf), &len));
		zassert_equal(len, 1168);
	}
	zassert_ok(courier_port_storage_remove(6, 0));
	zassert_ok(courier_port_storage_remove(6, 1));
	zassert_ok(courier_port_storage_store(6, 200, want, 1168));
}

/* --- Loss of power ------------------------------------------------------------------------ */

/* Records of the workload: many small ones that change often, some large ones. */
static const struct {
	uint8_t area;
	uint8_t id;
	uint16_t max;
} records[] = {
	{1, 0, 255}, {2, 0, 12},   {3, 0, 540},  {4, 0, 100},  {4, 1, 60},   {4, 2, 60},
	{4, 3, 60},  {5, 0, 220},  {6, 0, 1168}, {6, 1, 40},   {6, 2, 1168}, {6, 3, 40},
	{7, 0, 60},  {7, 1, 1168}, {8, 0, 160},  {9, 1, 4},
};
static uint32_t now[ARRAY_SIZE(records)];

static void check_all(size_t except)
{
	for (size_t i = 0; i < ARRAY_SIZE(records); i++) {
		if (i != except) {
			zassert_equal(version_of(records[i].area, records[i].id, records[i].max),
				      now[i], "record %u", (unsigned int)i);
		}
	}
}

/*
 * Runs one write with a loss of power after every `step`-th byte. Before each run the memory
 * has the same content. After the restart the record is the old one or the new one, all other
 * records are unchanged, and the storage takes a new write.
 */
static uint32_t cut_everywhere(size_t i, uint32_t next, uint32_t step, uint32_t *cuts)
{
	uint32_t total, old_seen = 0, new_seen = 0;

	memcpy(snapshot, part, PART_SIZE);
	zassert_ok(restart());
	written = 0;
	if (next == 0) {
		zassert_ok(courier_port_storage_remove(records[i].area, records[i].id));
	} else {
		zassert_ok(put(records[i].area, records[i].id, next, records[i].max));
	}
	total = written;

	for (uint32_t cut = 0; cut <= total;
	     cut = cut < total ? MIN(cut + step, total) : total + 1) {
		uint32_t v;
		int r;

		memcpy(part, snapshot, PART_SIZE);
		zassert_ok(restart());
		written = 0;
		cut_after = cut;
		if (next == 0) {
			(void)courier_port_storage_remove(records[i].area, records[i].id);
		} else {
			(void)put(records[i].area, records[i].id, next, records[i].max);
		}
		r = restart();
		zassert_ok(r, "mount after a cut at %u of %u: %d", cut, total, r);
		v = version_of(records[i].area, records[i].id, records[i].max);
		zassert_true(v == now[i] || v == next, "cut at %u of %u: version %u", cut, total, v);
		old_seen += v == now[i];
		new_seen += v == next;
		check_all(i);
		/* The storage still works, also after one more restart. */
		if (cut % 7 == 0) {
			zassert_ok(put(9, 200, cut + 1, 60));
			zassert_ok(restart());
			v = version_of(9, 200, 60);
			zassert_equal(v, cut + 1, "write after a cut at %u of %u: version %u", cut,
				      total, v);
			check_all(i);
		}
		(*cuts)++;
	}
	if (total > 0) {
		zassert_true(old_seen > 0 && new_seen > 0);
	}
	/* Continue from the complete write. */
	memcpy(part, snapshot, PART_SIZE);
	zassert_ok(restart());
	if (next == 0) {
		zassert_ok(courier_port_storage_remove(records[i].area, records[i].id));
	} else {
		zassert_ok(put(records[i].area, records[i].id, next, records[i].max));
	}
	now[i] = next;
	return total;
}

static uint32_t prng = 1;
static uint32_t rnd(uint32_t n)
{
	prng ^= prng << 13;
	prng ^= prng >> 17;
	prng ^= prng << 5;
	return prng % n;
}

/* `step` equal to the write block: whole lines. `step` 1: a torn line. */
static void power_loss(uint32_t writes, uint32_t step)
{
	uint32_t cuts = 0, collections = 0, next = 1;

	memset(now, 0, sizeof(now));
	for (uint32_t n = 0; n < writes; n++) {
		size_t i = rnd(ARRAY_SIZE(records));
		bool rm = now[i] != 0 && rnd(5) == 0;
		uint32_t total = cut_everywhere(i, rm ? 0 : ++next, step, &cuts);

		/* More bytes than the record itself: NVS closed a sector and collected. */
		collections += total > (uint32_t)records[i].max + 64;
	}
	TC_PRINT("step %u: %u writes, %u cuts, %u with garbage collection\n", step, writes, cuts,
		 collections);
	zassert_true(collections > 0, "the workload must reach the garbage collection");
}

ZTEST(storage, test_power_loss_at_every_write_block)
{
	prng = 0x1234567;
	power_loss(400, flash_get_write_block_size(flash));
}

ZTEST(storage, test_power_loss_at_every_byte)
{
	prng = 0x7654321;
	power_loss(60, 1);
}

/* A second loss of power while the mount repairs the first one. */
ZTEST(storage, test_power_loss_during_recovery)
{
	static uint8_t broken[PART_SIZE];
	uint32_t next = 1, mounts = 0;

	memset(now, 0, sizeof(now));
	prng = 0xabcdef;
	for (uint32_t n = 0; n < 250; n++) {
		size_t i = rnd(ARRAY_SIZE(records));
		uint32_t v = ++next, total;

		memcpy(snapshot, part, PART_SIZE);
		written = 0;
		zassert_ok(put(records[i].area, records[i].id, v, records[i].max));
		total = written;
		if (total > (uint32_t)records[i].max + 64) {
			/* A write with garbage collection. Cut it at some places, and cut the
			 * repair of each.
			 */
			for (uint32_t c = 0; c < 12; c++) {
				uint32_t repair;

				memcpy(part, snapshot, PART_SIZE);
				zassert_ok(restart());
				written = 0;
				cut_after = (total * c / 12) & ~15U;
				(void)put(records[i].area, records[i].id, v, records[i].max);
				memcpy(broken, part, PART_SIZE);
				zassert_ok(restart());
				repair = written;
				for (uint32_t d = 0; d <= repair; d += 16) {
					uint32_t got;

					memcpy(part, broken, PART_SIZE);
					cut_after = d;
					written = 0;
					(void)courier_port_storage_init();
					zassert_ok(restart());
					got = version_of(records[i].area, records[i].id,
							 records[i].max);
					zassert_true(got == now[i] || got == v);
					check_all(i);
					mounts++;
				}
			}
			memcpy(part, snapshot, PART_SIZE);
			zassert_ok(restart());
			zassert_ok(put(records[i].area, records[i].id, v, records[i].max));
		}
		now[i] = v;
	}
	TC_PRINT("%u interrupted repairs\n", mounts);
	zassert_true(mounts > 100);
}

ZTEST_SUITE(storage, NULL, setup, before, NULL, NULL);
