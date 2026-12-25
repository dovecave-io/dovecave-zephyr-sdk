/*
 * Dovecave firmware update sample. It works with any Courier server.
 *
 * The SDK checks the signature, loads the image and starts it for a trial. The application only
 * decides whether the new image works (self_test).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>

#include <courier/client.h>
#include <dovecave/update.h>

#include "test_options.h"

LOG_MODULE_REGISTER(fw_update, LOG_LEVEL_INF);

/* MCUboot runs before this image and sets the debug port in its own start code. */
BUILD_ASSERT(!(IS_ENABLED(CONFIG_NRF_APPROTECT_LOCK) && IS_ENABLED(CONFIG_BOOTLOADER_MCUBOOT)) ||
		     IS_ENABLED(CONFIG_SAMPLE_BOOTLOADER_LOCKS_DEBUG_PORT),
	     "The debug port lock needs MCUboot with the lock: build with sysbuild and "
	     "-DSB_CONFIG_SAMPLE_PRODUCTION=y, not with production.conf alone.");

/* Bluetooth, the stack and its storage run already. A product tests its sensors here. */
static bool self_test(void *user_data)
{
	ARG_UNUSED(user_data);
	return !test_fail;
}

int main(void)
{
	struct mcuboot_img_header h;
	char text[24];

	LOG_INF("Dovecave firmware update sample. Experimental, no cryptographic review.");
	if (boot_read_bank_header(PARTITION_ID(slot0_partition), &h, sizeof(h)) == 0) {
		snprintk(text, sizeof(text), "%u.%u.%u", h.h.v1.sem_ver.major,
			 h.h.v1.sem_ver.minor, h.h.v1.sem_ver.revision);
	} else {
		snprintk(text, sizeof(text), "unknown");
	}
	LOG_INF("image version %s", text);

	test_hang();
	/* Resets the device if the start fails, so that MCUboot restores the previous image. */
	dovecave_update_self_test_set(self_test, NULL);
	(void)courier_client_start(NULL);
	courier_client_wait_ready(K_FOREVER);
	(void)courier_client_send_text("version", text, NULL, NULL);
	return 0;
}
