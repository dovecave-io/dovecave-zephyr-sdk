/*
 * Test image (test-crash.conf): crashes on command. After the restart the device sends a report.
 *
 *   crash null|overflow|assert|oops|watchdog    ends in a reset
 *   report status|log|on|off                    state of the diagnostics
 *
 * The code for the reports is in the SDK. An application needs the Kconfig options, the region of
 * RAM in the devicetree and nothing in its source.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/__assert.h>

#include <app_version.h>
#include <courier/client.h>
#include <courier/courier.h>
#include <dovecave/diagnostics.h>

LOG_MODULE_REGISTER(crash_test, LOG_LEVEL_INF);

/* Not inlined, so that a report shows each function also in an optimized build. */

static __noinline void store_value(int *target, int value)
{
	*target = value;
}

static __noinline void null_access(void)
{
	int *volatile target = NULL;

	store_value(target, 1);
	LOG_ERR("the memory at address 0 can be written");
}

static __noinline void call_missing(void)
{
	void (*volatile handler)(void) = NULL;

	handler();
	LOG_ERR("call through a NULL pointer did not fail");
}

static __noinline void bad_address(void)
{
	int *volatile target = (int *)0xfffffff0;

	store_value(target, 1);
	LOG_ERR("no fault");
}

/* The compiler finds the defect, and the build with -Werror would stop. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winfinite-recursion"
static __noinline int parse_nested(int depth)
{
	volatile uint8_t line[128];

	line[depth % sizeof(line)] = (uint8_t)depth;
	/* No end: a defect of a parser for nested input. */
	return parse_nested(depth + 1) + line[0];
}
#pragma GCC diagnostic pop

static __noinline void check_range(int percent)
{
	__ASSERT(percent <= 100, "percent %d", percent);
}

static __noinline void open_valve(int percent)
{
	check_range(percent);
	LOG_INF("valve %d", percent);
}

static __noinline void unknown_state(void)
{
	k_oops();
}

#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(watchdog0)) && defined(CONFIG_WATCHDOG)
static int hang(void)
{
	const struct device *wdt = DEVICE_DT_GET(DT_ALIAS(watchdog0));
	const struct wdt_timeout_cfg cfg = {.window.max = 1000, .flags = WDT_FLAG_RESET_SOC};
	int r = device_is_ready(wdt) ? wdt_install_timeout(wdt, &cfg) : -ENODEV;

	if (r >= 0) {
		r = wdt_setup(wdt, 0);
	}
	if (r < 0) {
		return r;
	}
	(void)irq_lock();
	for (;;) {
	}
}
#else
static int hang(void)
{
	return -ENOTSUP;
}
#endif

static void prepare_crash(const char *what)
{
	LOG_WRN("crash \"%s\" on command", what);
	k_sleep(K_MSEC(100));
}

static int cmd_null(const struct shell *sh, size_t argc, char **argv)
{
	if (IS_ENABLED(CONFIG_ARCH_POSIX)) {
		/* The operating system would end the process, without the error handler. */
		shell_error(sh, "not in the simulation");
		return -ENOTSUP;
	}
	prepare_crash(argv[0]);
	null_access();
	return 0;
}

static int cmd_call(const struct shell *sh, size_t argc, char **argv)
{
	prepare_crash(argv[0]);
	call_missing();
	return 0;
}

static int cmd_address(const struct shell *sh, size_t argc, char **argv)
{
	prepare_crash(argv[0]);
	bad_address();
	return 0;
}

static int cmd_overflow(const struct shell *sh, size_t argc, char **argv)
{
	if (IS_ENABLED(CONFIG_ARCH_POSIX)) {
		shell_error(sh, "not in the simulation");
		return -ENOTSUP;
	}
	prepare_crash(argv[0]);
	return parse_nested(1);
}

static int cmd_assert(const struct shell *sh, size_t argc, char **argv)
{
	prepare_crash(argv[0]);
	open_valve(120);
	return 0;
}

static int cmd_oops(const struct shell *sh, size_t argc, char **argv)
{
	prepare_crash(argv[0]);
	unknown_state();
	return 0;
}

static int cmd_watchdog(const struct shell *sh, size_t argc, char **argv)
{
	int r;

	prepare_crash(argv[0]);
	r = hang();
	shell_error(sh, "this board has no watchdog (%d)", r);
	return r;
}

SHELL_STATIC_SUBCMD_SET_CREATE(crash_commands,
	SHELL_CMD_ARG(null, NULL, "Write through a NULL pointer", cmd_null, 1, 0),
	SHELL_CMD_ARG(call, NULL, "Call through a NULL pointer", cmd_call, 1, 0),
	SHELL_CMD_ARG(address, NULL, "Write to a wrong address", cmd_address, 1, 0),
	SHELL_CMD_ARG(overflow, NULL, "Recursion without an end", cmd_overflow, 1, 0),
	SHELL_CMD_ARG(assert, NULL, "Failed assertion", cmd_assert, 1, 0),
	SHELL_CMD_ARG(oops, NULL, "k_oops()", cmd_oops, 1, 0),
	SHELL_CMD_ARG(watchdog, NULL, "Endless loop without interrupts", cmd_watchdog, 1, 0),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(crash, &crash_commands, "Crashes the device", NULL);

#ifdef CONFIG_DOVECAVE_DIAGNOSTICS
static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	struct dovecave_diagnostics_status s;
	int r = dovecave_diagnostics_status(&s);

	if (r != 0) {
		shell_error(sh, "%d", r);
		return r;
	}
	shell_print(sh, "reports %s, %u messages wait, %u more reports, %u crashes without a report",
		    s.enabled ? "on" : "off", s.waiting, s.credits, s.dropped);
	return 0;
}

static int cmd_log(const struct shell *sh, size_t argc, char **argv)
{
	int r = dovecave_diagnostics_log_send();

	shell_print(sh, "log: %d", r);
	return r;
}

static int cmd_on(const struct shell *sh, size_t argc, char **argv)
{
	return dovecave_diagnostics_enable(true);
}

static int cmd_off(const struct shell *sh, size_t argc, char **argv)
{
	return dovecave_diagnostics_enable(false);
}

/* The stored messages as they go to the server. */
static int cmd_dump(const struct shell *sh, size_t argc, char **argv)
{
	static uint8_t data[COURIER_DATA_MAX];

	for (uint16_t n = 1; n <= 9; n++) {
		int len = courier_data_load(CONFIG_DOVECAVE_DIAGNOSTICS_DATA_ID + n, data, sizeof(data));

		if (len <= 0) {
			continue;
		}
		shell_fprintf(sh, SHELL_NORMAL, "message %u %d ", n, len);
		for (int i = 0; i < len; i++) {
			shell_fprintf(sh, SHELL_NORMAL, "%02x", data[i]);
		}
		shell_print(sh, " end");
	}
	return 0;
}

/* For repeated tests: all four reports are available again after the next start. */
static int cmd_reset(const struct shell *sh, size_t argc, char **argv)
{
	return courier_data_remove(CONFIG_DOVECAVE_DIAGNOSTICS_DATA_ID);
}

SHELL_STATIC_SUBCMD_SET_CREATE(report_commands,
	SHELL_CMD_ARG(reset, NULL, "Forget the state, for tests", cmd_reset, 1, 0),
	SHELL_CMD_ARG(dump, NULL, "Print the stored messages", cmd_dump, 1, 0),
	SHELL_CMD_ARG(status, NULL, "State", cmd_status, 1, 0),
	SHELL_CMD_ARG(log, NULL, "Send the last log lines now", cmd_log, 1, 0),
	SHELL_CMD_ARG(on, NULL, "Make reports", cmd_on, 1, 0),
	SHELL_CMD_ARG(off, NULL, "Make no reports, delete the present one", cmd_off, 1, 0),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(report, &report_commands, "Diagnostics of the device", NULL);
#endif

