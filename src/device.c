/*
 * What the message hello says about the device: reason of the reset, digest of the image.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>

#ifdef CONFIG_BOOTLOADER_MCUBOOT
#include <psa/crypto.h>
#endif

#include "internal.h"

uint32_t device_reset_reason(void)
{
	uint32_t cause;

	if (hwinfo_get_reset_cause(&cause) != 0) {
		return DC_RESET_UNKNOWN;
	}
	(void)hwinfo_clear_reset_cause();
	/* More than one bit can be set. The faults come first. */
	if (cause & RESET_WATCHDOG) {
		return DC_RESET_WATCHDOG;
	}
	if (cause & RESET_CPU_LOCKUP) {
		return DC_RESET_FAULT;
	}
	if (cause & RESET_BROWNOUT) {
		return DC_RESET_BROWNOUT;
	}
	if (cause & RESET_SOFTWARE) {
		return DC_RESET_SOFTWARE;
	}
	if (cause & RESET_PIN) {
		return DC_RESET_PIN;
	}
	/* The register of the nRF53 is zero after power on. */
	return cause == 0 || (cause & RESET_POR) ? DC_RESET_POWER_ON : DC_RESET_UNKNOWN;
}

#ifdef CONFIG_BOOTLOADER_MCUBOOT

#ifndef PARTITION_DEVICE
#define PARTITION_DEVICE FIXED_PARTITION_DEVICE
#define PARTITION_OFFSET FIXED_PARTITION_OFFSET
#define PARTITION_SIZE   FIXED_PARTITION_SIZE
#endif

#define HEADER_MAGIC 0x96f3b83d
#define TLV_MAGIC    0x6907

int device_image_digest(uint8_t digest[DC_DIGEST_LEN])
{
	const struct device *flash = PARTITION_DEVICE(slot0_partition);
	const off_t start = PARTITION_OFFSET(slot0_partition);
	const uint32_t slot = PARTITION_SIZE(slot0_partition);
	psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
	static uint8_t buf[256];
	uint8_t hash[32];
	size_t hash_len;
	uint32_t len;
	int r = flash_read(flash, start, buf, 16);

	if (r != 0) {
		return r;
	}
	if (sys_get_le32(buf) != HEADER_MAGIC || sys_get_le32(&buf[12]) >= slot) {
		return -ENOENT;
	}
	/* Header, code and protected TLVs. */
	len = sys_get_le16(&buf[8]) + sys_get_le16(&buf[10]) + sys_get_le32(&buf[12]);
	if (len > slot - 4) {
		return -ENOENT;
	}
	r = flash_read(flash, start + len, buf, 4);
	if (r != 0) {
		return r;
	}
	if (sys_get_le16(buf) != TLV_MAGIC) {
		return -ENOENT;
	}
	len += sys_get_le16(&buf[2]);
	if (len > slot) {
		return -ENOENT;
	}
	if (psa_crypto_init() != PSA_SUCCESS || psa_hash_setup(&op, PSA_ALG_SHA_256) != PSA_SUCCESS) {
		return -EIO;
	}
	for (uint32_t at = 0; at < len && r == 0; at += sizeof(buf)) {
		size_t n = MIN(sizeof(buf), len - at);

		r = flash_read(flash, start + at, buf, n);
		if (r == 0 && psa_hash_update(&op, buf, n) != PSA_SUCCESS) {
			r = -EIO;
		}
	}
	if (r != 0 || psa_hash_finish(&op, hash, sizeof(hash), &hash_len) != PSA_SUCCESS) {
		(void)psa_hash_abort(&op);
		return r != 0 ? r : -EIO;
	}
	memcpy(digest, hash, DC_DIGEST_LEN);
	return 0;
}

#else

int device_image_digest(uint8_t digest[DC_DIGEST_LEN])
{
	memset(digest, 0, DC_DIGEST_LEN);
	return 0;
}

#endif
