/*
 * Dovecave firmware update: the image in the MCUboot slots, the trial of a new image, the reset.
 *
 * The Courier library verifies the manifest, the blocks and the digest, and decrypts. This file
 * reads and writes the slots, hands the new image to MCUboot for one trial boot and resets.
 * MCUboot verifies the image again with its own key. It restores the previous image at the next
 * reset if the new one does not confirm itself.
 *
 * The library writes the image in blocks of 4 KB, each one complete and from its start. A block that
 * a power loss interrupted is written again. On a memory with erase units (NOR flash) the start of
 * a block erases its sectors. This needs sectors of 4 KB or a whole fraction of it; the device
 * refuses every offer with other sectors.
 *
 * It calls the functions courier_port_fw_* of this file (courier/firmware.h). Every function runs in
 * the Courier thread, except prepare(), started(), the public functions and the guard of the trial
 * boot.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/dfu/mcuboot.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/util.h>

#include <courier/extension.h>
#include <courier/firmware.h>
#include <dovecave/update.h>

#ifdef CONFIG_DOVECAVE_DIAGNOSTICS
#include "diagnostics.h"
#endif

LOG_MODULE_REGISTER(dovecave_update, CONFIG_DOVECAVE_LOG_LEVEL);

/* Zephyr before 4.4 has the older names. */
#ifndef PARTITION_ID
#define PARTITION_ID FIXED_PARTITION_ID
#endif

#define RUNNING_ID PARTITION_ID(slot0_partition)
#define NEW_ID     PARTITION_ID(slot1_partition)

#define WRITE_UNIT_MAX 32
/* BLOB_BLOCK of the core. */
#define BLOCK_SIZE     4096U
/* Time between the hand-over and the reset, for the last frames of a session. */
#define RESET_DELAY_MS 3000

static struct courier_fw_trust trust;
static bool (*self_test)(void *user_data);
static void *self_test_data;
/* Uptime of the reset and end of the time for the self test. 0 = none. */
static int64_t reset_at;
static int64_t trial_until;

/* --- Guard of the trial boot -----------------------------------------------------------------
 *
 * MCUboot runs an image for a trial and restores the previous image at the next reset, as long
 * as the image did not confirm itself. An image that fails before the Courier thread runs
 * would never cause that reset. The guard therefore starts before main() and does not depend
 * on a thread: a kernel timer resets the device from its interrupt. With
 * CONFIG_DOVECAVE_FW_TRIAL_WATCHDOG a hardware watchdog does the same if the kernel itself hangs.
 *
 * The time is the time for the self test plus a margin. The timeout of poll() comes
 * first in a working image and records the failed test before the reset.
 */
#define GUARD_MARGIN_S 30
#define GUARD_S        (CONFIG_DOVECAVE_FW_TRIAL_TIMEOUT_S + GUARD_MARGIN_S)

static void guard_expired(struct k_timer *timer);
static K_TIMER_DEFINE(guard, guard_expired, NULL);
static atomic_t guard_confirmed;

#ifdef CONFIG_DOVECAVE_FW_TRIAL_WATCHDOG
static const struct device *const wdt = DEVICE_DT_GET(DT_ALIAS(watchdog0));
static int wdt_channel = -1;

static void wdt_start(void)
{
	const struct wdt_timeout_cfg cfg = {
		.window.max = (GUARD_S + GUARD_MARGIN_S) * MSEC_PER_SEC,
		.flags = WDT_FLAG_RESET_SOC,
	};
	int r;

	if (!device_is_ready(wdt)) {
		LOG_ERR("trial watchdog not ready");
		return;
	}
	wdt_channel = wdt_install_timeout(wdt, &cfg);
	r = wdt_channel < 0 ? wdt_channel : wdt_setup(wdt, WDT_OPT_PAUSE_HALTED_BY_DBG);
	if (r != 0) {
		LOG_ERR("trial watchdog: %d", r);
		wdt_channel = -1;
	}
}

/* After the confirmation. Returns false if the watchdog runs on and needs a feed. */
static bool wdt_stop(void)
{
	if (wdt_channel < 0) {
		return true;
	}
	if (wdt_disable(wdt) == 0) {
		wdt_channel = -1;
		return true;
	}
	return false;
}
#else
static void wdt_start(void)
{
}

static bool wdt_stop(void)
{
	return true;
}
#endif

static void guard_expired(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	if (atomic_get(&guard_confirmed) != 0) {
#ifdef CONFIG_DOVECAVE_FW_TRIAL_WATCHDOG
		/* This watchdog cannot stop. The confirmed image feeds it until the next reset. */
		if (wdt_channel >= 0) {
			(void)wdt_feed(wdt, wdt_channel);
		}
#endif
		return;
	}
	LOG_ERR("the new image did not confirm itself in %d s, reset", GUARD_S);
	LOG_PANIC();
	sys_reboot(SYS_REBOOT_COLD);
}

static void guard_end(void)
{
	atomic_set(&guard_confirmed, 1);
	if (wdt_stop()) {
		k_timer_stop(&guard);
	} else {
		k_timer_start(&guard, K_SECONDS(GUARD_MARGIN_S), K_SECONDS(GUARD_MARGIN_S));
	}
}

static int guard_init(void)
{
	/* "Revert" means: this image runs for a trial and is not confirmed. */
	if (mcuboot_swap_type() == BOOT_SWAP_TYPE_REVERT) {
		LOG_INF("trial boot: the image has %d s to confirm itself", GUARD_S);
		k_timer_start(&guard, K_SECONDS(GUARD_S), K_NO_WAIT);
		wdt_start();
	}
	return 0;
}
/* After the flash driver, before main(). */
SYS_INIT(guard_init, APPLICATION, 0);

int courier_port_fw_trust(struct courier_fw_trust *out)
{
	if (trust.author_key_count == 0) {
		return -ENOENT;
	}
	*out = trust;
	return 0;
}

/* Parts of the new slot: [0, start) stays empty, [start, end) holds the image, [end, size) holds
 * the records of MCUboot.
 */
struct layout {
	uint32_t start;
	uint32_t end;
	/* The memory needs an erase before a write. */
	bool erase;
};

static int layout_get(const struct flash_area *fa, struct layout *l)
{
	const struct flash_parameters *p = flash_get_parameters(flash_area_get_device(fa));
	uint32_t align = flash_area_align(fa);
	struct flash_pages_info page;
	uint32_t records;
	int r;

	if (align > WRITE_UNIT_MAX || align > CONFIG_MCUBOOT_BOOT_MAX_ALIGN) {
		/* MCUboot asserts the last condition when it writes the trailer. */
		return -ENOTSUP;
	}
	r = flash_get_page_info_by_offs(flash_area_get_device(fa), fa->fa_off, &page);
	if (r != 0) {
		return r;
	}
	l->erase = (flash_params_get_erase_cap(p) & FLASH_ERASE_C_EXPLICIT) != 0;
	if (l->erase && BLOCK_SIZE % page.size != 0) {
		return -ENOTSUP;
	}
	/* Upper limit for every swap mode: 3 status entries per sector and 5 fields. MCUboot
	 * aligns the fields to 8 bytes or more.
	 */
	align = MAX(align, 8U);
	records = ROUND_UP(fa->fa_size / page.size * 3U * align + 5U * align, page.size);
	l->start = IS_ENABLED(CONFIG_DOVECAVE_FW_IMAGE_IN_SECOND_SECTOR) ? page.size : 0;
	if (records + l->start >= fa->fa_size) {
		return -ENOSPC;
	}
	l->end = fa->fa_size - records;
	return 0;
}

uint32_t courier_port_fw_image_max(void)
{
	const struct flash_area *fa;
	struct layout l;
	int r = flash_area_open(NEW_ID, &fa);

	if (r == 0) {
		r = layout_get(fa, &l);
		flash_area_close(fa);
	}
	if (r != 0) {
		LOG_ERR("no place for an image: %d", r);
		return 0;
	}
	return l.end - l.start;
}

int courier_port_fw_read(uint8_t slot, uint32_t offset, uint8_t *buf, size_t len)
{
	const struct flash_area *fa;
	struct layout l = {0};
	int r = flash_area_open(slot == 0 ? RUNNING_ID : NEW_ID, &fa);

	if (r != 0) {
		return r;
	}
	if (slot == 0) {
		l.end = fa->fa_size;
	} else {
		r = layout_get(fa, &l);
	}
	if (r == 0 && (offset > l.end - l.start || len > l.end - l.start - offset)) {
		r = -EINVAL;
	}
	if (r == 0) {
		r = flash_area_read(fa, l.start + offset, buf, len);
	}
	flash_area_close(fa);
	return r;
}

int courier_port_fw_write(uint32_t offset, const uint8_t *data, size_t len)
{
	const struct flash_area *fa;
	struct layout l;
	uint8_t last[WRITE_UNIT_MAX];
	size_t whole;
	int r = flash_area_open(NEW_ID, &fa);

	if (r != 0) {
		return r;
	}
	r = layout_get(fa, &l);
	if (r == 0 && (offset > l.end - l.start || len > l.end - l.start - offset)) {
		r = -EINVAL;
	}
	if (r == 0) {
		if (l.erase && offset % BLOCK_SIZE == 0) {
			r = flash_area_erase(fa, l.start + offset,
					     MIN(BLOCK_SIZE, l.end - l.start - offset));
		}
		whole = ROUND_DOWN(len, flash_area_align(fa));
		if (r == 0 && whole > 0) {
			r = flash_area_write(fa, l.start + offset, data, whole);
		}
		if (r == 0 && whole < len) {
			/* The end of the image. The area ends on a sector, so the rest fits. */
			memset(last, 0xff, sizeof(last));
			memcpy(last, data + whole, len - whole);
			r = flash_area_write(fa, l.start + offset + whole, last,
					     flash_area_align(fa));
		}
	}
	flash_area_close(fa);
	if (r != 0) {
		LOG_ERR("image write: %d", r);
	}
	return r;
}

/* A power loss inside of this function leaves no valid request, or a complete one. The state
 * machine calls it again after the start if the request is not there.
 */
static int request_trial_boot(void)
{
	const struct flash_area *fa;
	struct layout l;
	int r = flash_area_open(NEW_ID, &fa);

	if (r != 0) {
		return r;
	}
	r = layout_get(fa, &l);
	/* Records of an earlier swap would change the meaning of the request. */
	if (r == 0) {
		r = flash_area_flatten(fa, l.end, fa->fa_size - l.end);
	}
	if (r == 0 && l.start > 0) {
		r = flash_area_flatten(fa, 0, l.start);
	}
	flash_area_close(fa);
	return r == 0 ? boot_request_upgrade(BOOT_UPGRADE_TEST) : r;
}

void courier_port_fw_install(const struct courier_fw_manifest *manifest, uint8_t image_ok)
{
	int r = image_ok ? request_trial_boot() : -EBADMSG;

	if (r != 0) {
		/* The same image starts again. The state machine then reports a failed update. */
		LOG_ERR("image %u is not installed: %d", (uint32_t)manifest->sequence, r);
	} else {
		LOG_INF("image %u: trial boot", (uint32_t)manifest->sequence);
#ifdef CONFIG_DOVECAVE_DIAGNOSTICS
		diag_trial_start();
#endif
	}
	reset_at = k_uptime_get() + RESET_DELAY_MS;
}

void courier_port_fw_restore_previous(void)
{
	/* Not reached: the device rejects offers with a server check. */
	LOG_ERR("a confirmed image cannot be reverted");
}

/* --- Trial of a new image ------------------------------------------------------------------- */

static bool trial_pending(void)
{
	return courier_fw_state() == COURIER_FW_TRIAL_BOOT && reset_at == 0;
}

static int trial_result(bool passed)
{
	int r;

	if (!trial_pending()) {
		return -EINVAL;
	}
	if (passed) {
		/* The bootloader comes first. After a power loss between both steps the new image
		 * runs, is confirmed, and reports its test again. In the other order the previous
		 * image could run with the new sequence number.
		 */
		r = boot_write_img_confirmed();
		if (r != 0) {
			LOG_ERR("confirm: %d", r);
			return -EIO;
		}
		guard_end();
		return courier_fw_trial_result(true);
	}
	r = courier_fw_trial_result(false);
	reset_at = k_uptime_get() + RESET_DELAY_MS;
	return r;
}

/* Runs in the Courier thread after each event. Returns the uptime of the next call. */
static int64_t poll(void)
{
	int64_t now = k_uptime_get();

	if (reset_at != 0) {
		if (now >= reset_at) {
			LOG_INF("reset for the bootloader");
			LOG_PANIC();
			sys_reboot(SYS_REBOOT_COLD);
		}
		return reset_at;
	}
	if (!trial_pending()) {
		trial_until = 0;
		return INT64_MAX;
	}
	if (trial_until == 0) {
		trial_until = now + CONFIG_DOVECAVE_FW_TRIAL_TIMEOUT_S * MSEC_PER_SEC;
	} else if (now >= trial_until) {
		LOG_ERR("no result of the self test");
		(void)trial_result(false);
		return reset_at;
	}
	return trial_until;
}

/* --- Start ---------------------------------------------------------------------------------- */

static int add_key(const char *hex)
{
	size_t len = strlen(hex);

	if (len == 0) {
		return 0;
	}
	if (len != 130 || hex2bin(hex, len, trust.author_keys[trust.author_key_count], 65) != 65) {
		LOG_ERR("an author key has not 130 hex digits");
		return -EINVAL;
	}
	trust.author_key_count++;
	return 0;
}

static int id_from_hex(const char *hex, uint8_t id[16])
{
	return strlen(hex) == 32 && hex2bin(hex, 32, id, 16) == 16 ? 0 : -EINVAL;
}

/* The values are part of the image: MCUboot protects them. */
static int prepare(void)
{
	trust = (struct courier_fw_trust){0};
	if (CONFIG_DOVECAVE_FW_AUTHOR_KEY[0] == '\0') {
		LOG_WRN("CONFIG_DOVECAVE_FW_AUTHOR_KEY is empty: the device refuses every update");
		return 0;
	}
	if (id_from_hex(CONFIG_DOVECAVE_FW_VENDOR_ID, trust.vendor_id) != 0 ||
	    id_from_hex(CONFIG_DOVECAVE_FW_CLASS_ID, trust.class_id) != 0) {
		LOG_ERR("CONFIG_DOVECAVE_FW_VENDOR_ID or _CLASS_ID has not 32 hex digits");
		return -EINVAL;
	}
	if (add_key(CONFIG_DOVECAVE_FW_AUTHOR_KEY) != 0 ||
	    add_key(CONFIG_DOVECAVE_FW_AUTHOR_KEY_2) != 0) {
		return -EINVAL;
	}
	return 0;
}

static int pending_call(void *arg)
{
	ARG_UNUSED(arg);
	return trial_pending() ? 1 : 0;
}

static int result_call(void *arg)
{
	return trial_result(*(const bool *)arg);
}

static int sequence_call(void *arg)
{
	ARG_UNUSED(arg);
	return courier_fw_sequence_set(CONFIG_DOVECAVE_FW_SEQUENCE);
}

static int state_call(void *arg)
{
	ARG_UNUSED(arg);
	return courier_fw_state();
}

/* Runs in the thread that called courier_client_start(). */
static void started(void)
{
	bool passed;
	int r;

	if (courier_extension_call(pending_call, NULL) == 1) {
		passed = self_test == NULL || self_test(self_test_data);
		r = courier_extension_call(result_call, &passed);
		LOG_INF("self test of the new image %s (%d)", passed ? "passed" : "failed", r);
	} else if (CONFIG_DOVECAVE_FW_SEQUENCE > 0) {
		/* Fails during an update. The next start repeats it. */
		(void)courier_extension_call(sequence_call, NULL);
	}
}
COURIER_EXTENSION_DEFINE(dovecave_update, prepare, started, poll, NULL);

/* --- Application ----------------------------------------------------------------------------- */

void dovecave_update_self_test_set(bool (*test)(void *user_data), void *user_data)
{
	self_test_data = user_data;
	self_test = test;
}

int dovecave_update_state(void)
{
	return courier_extension_call(state_call, NULL);
}

bool dovecave_update_trial_pending(void)
{
	return courier_extension_call(pending_call, NULL) == 1;
}
