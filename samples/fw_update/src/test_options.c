/* SPDX-License-Identifier: Apache-2.0 */
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "cmdline.h"
#include "posix_native_task.h"
#include "test_options.h"

bool test_fail;
static bool hang;

static void add_options(void)
{
	static struct args_struct_t options[] = {
		{.is_switch = true,
		 .option = "fail_test",
		 .type = 'b',
		 .dest = &test_fail,
		 .descript = "The self test of a new image fails"},
		{.is_switch = true,
		 .option = "hang_start",
		 .type = 'b',
		 .dest = &hang,
		 .descript = "The image hangs before it starts Bluetooth and the stack"},
		ARG_TABLE_ENDMARKER,
	};

	native_add_command_line_opts(options);
}
NATIVE_TASK(add_options, PRE_BOOT_1, 1);

void test_hang(void)
{
	if (hang) {
		printk("test: the image hangs before the start\n");
		k_sleep(K_FOREVER);
	}
}
