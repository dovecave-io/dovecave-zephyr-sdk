/*
 * Records of the SDK on NVS: identifiers, boot counter, configuration. A device in the field has
 * these records. Do not change an identifier or a layout.
 *
 * The partition belongs to this file alone. The storage partition of Courier has its own NVS
 * instance: a second one on the same partition would destroy records of both.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>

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

#include "contract.h"
#include "store.h"

#if DT_NODE_EXISTS(DT_NODELABEL(dovecave_partition))
#define STORAGE dovecave_partition
#else
/* Partition manager of the nRF Connect SDK, see pm_static_<board>.yml. */
#define STORAGE nvs_storage
#endif

BUILD_ASSERT(PARTITION_EXISTS(STORAGE), "add the partition dovecave_partition: docs/porting.md");
BUILD_ASSERT(PARTITION_OFFSET(STORAGE) >=
			     PARTITION_OFFSET(storage_partition) + PARTITION_SIZE(storage_partition) ||
		     PARTITION_OFFSET(STORAGE) + PARTITION_SIZE(STORAGE) <=
			     PARTITION_OFFSET(storage_partition),
	     "the partition overlaps with the storage of Courier");

enum { ID_IDS = 1, ID_BOOT = 2, ID_SETTINGS = 3 };

static struct nvs_fs fs;

/* Returns 0 only for a record with exactly len bytes. */
static int load(uint16_t id, void *data, size_t len)
{
	ssize_t n = nvs_read(&fs, id, data, len);

	return n < 0 ? (int)n : (size_t)n == len ? 0 : -EIO;
}

static int save(uint16_t id, const void *data, size_t len)
{
	/* NVS does not write an equal record again and returns 0. */
	ssize_t n = nvs_write(&fs, id, data, len);

	return n < 0 ? (int)n : 0;
}

int store_init(void)
{
	struct flash_pages_info page;
	int r;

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
	return nvs_mount(&fs);
}

int store_ids_load(struct dovecave_ids *ids)
{
	return load(ID_IDS, ids, sizeof(*ids));
}

int store_ids_save(const struct dovecave_ids *ids)
{
	return save(ID_IDS, ids, sizeof(*ids));
}

int store_next_boot(uint32_t *boot)
{
	uint8_t record[4] = {0};
	int r = load(ID_BOOT, record, sizeof(record));

	/* A damaged counter must not start again: Dovecave would drop the new measurements. */
	if (r != 0 && r != -ENOENT) {
		return r;
	}
	*boot = sys_get_le32(record) + 1;
	sys_put_le32(*boot, record);
	return save(ID_BOOT, record, sizeof(record));
}

int store_settings_load(struct dc_settings *s)
{
	uint8_t record[12];
	int r = load(ID_SETTINGS, record, sizeof(record));

	*s = (struct dc_settings){.interval_s = DC_INTERVAL_DEFAULT_S};
	if (r == -ENOENT) {
		return 0;
	}
	if (r == 0) {
		s->config_version = sys_get_le64(record);
		s->interval_s = sys_get_le32(&record[8]);
	}
	return r;
}

int store_settings_save(const struct dc_settings *s)
{
	uint8_t record[12];

	sys_put_le64(s->config_version, record);
	sys_put_le32(s->interval_s, &record[8]);
	return save(ID_SETTINGS, record, sizeof(record));
}
