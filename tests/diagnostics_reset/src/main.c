/*
 * One life of a device between two resets, controlled by the command line. run.py starts it again
 * and again with the same flash file. The file also has the region of RAM that a reset does not
 * change.
 *
 *   zephyr.exe -flash=<file> [-reset_cause=watchdog] -testargs <step>...
 *
 *   cut=<n>        the power fails at flash byte n
 *   answers=<a,b>  CoAP codes for the messages, for example 2.04,4.04. "none": no answer in the
 *                  lifetime. "never": no result. The last one repeats.
 *   real           the messages go into the queue of Courier
 *   crash=<way>    early as a step before "start": before Courier runs
 *   trial=<image>  this image ("own") or another one ("other") started a trial of an image
 *   start, sleep=<s>, log=<n>, fill, on, off, send-log, request, status
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/flash/flash_simulator.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/printk.h>

#include <cmdline.h>
#include <posix_board_if.h>

#include <courier/client.h>
#include <courier/courier_rs.h>
#include <dovecave/diagnostics.h>

#include "../../../src/diagnostics.h"
#include <courier/extension.h>

LOG_MODULE_REGISTER(life, LOG_LEVEL_INF);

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

/* --- Loss of power ------------------------------------------------------------------------- */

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

/* --- The server ---------------------------------------------------------------------------- */

static const char *answers = "never";
static bool real;
static struct courier_message message;

int __real_courier_extension_send(const struct courier_message *m, uint32_t *id);
enum courier_client_state __real_courier_client_state(void);

enum courier_client_state __wrap_courier_client_state(void)
{
	return __real_courier_client_state() == COURIER_CLIENT_CONNECTING ? COURIER_CLIENT_READY
									  : __real_courier_client_state();
}

/* The queue of Courier has no part in the messages to this server. */
int __real_courier_extension_queued(void);
int __wrap_courier_extension_queued(void)
{
	return real ? __real_courier_extension_queued() : 0;
}

static void answer_fn(struct k_work *work)
{
	struct courier_result result = {0};

	ARG_UNUSED(work);
	if (strncmp(answers, "none", 4) == 0) {
		result.status = -ETIMEDOUT;
	} else {
		result.code = (uint8_t)((answers[0] - '0') << 5 | atoi(&answers[2]));
	}
	if (strncmp(answers, "never", 5) != 0) {
		message.result(&result, message.user_data);
	}
	if (strchr(answers, ',') != NULL) {
		answers = strchr(answers, ',') + 1;
	}
}
static K_WORK_DELAYABLE_DEFINE(answer, answer_fn);

int __wrap_courier_extension_send(const struct courier_message *m, uint32_t *id)
{
	static uint32_t number = 0xf0000000U;
	const uint8_t *payload = m->payload;
	int r = real ? __real_courier_extension_send(m, id) : 0;

	printk("send %d %u %s ", r, (unsigned int)(k_uptime_get() / 1000), m->path);
	for (size_t i = 0; i < m->payload_len; i++) {
		printk("%02x", payload[i]);
	}
	printk("\n");
	if (!real) {
		*id = number++;
		message = *m;
		(void)k_work_schedule(&answer, K_MSEC(200));
	}
	return r;
}

/* --- Steps --------------------------------------------------------------------------------- */

static void crash_expiry(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	k_panic();
}
static K_TIMER_DEFINE(crash_timer, crash_expiry, NULL);

static void crash(const char *way)
{
	if (strcmp(way, "assert") == 0) {
		__ASSERT(false, "test");
	} else if (strcmp(way, "fatal") == 0) {
		courier_port_fatal(COURIER_FATAL_RANDOM);
	} else if (strcmp(way, "interrupt") == 0) {
		k_timer_start(&crash_timer, K_MSEC(5), K_NO_WAIT);
		k_sleep(K_SECONDS(1));
	} else if (strcmp(way, "twice") == 0) {
		/* An error handler of an application that does not reset at once. */
		dovecave_diagnostics_capture(K_ERR_KERNEL_OOPS, NULL);
	}
	k_oops();
}

static int start(void)
{
	struct courier_status s;
	int r = courier_client_start(NULL);

	if (r == 0) {
		r = courier_status_get(&s);
	}
	if (r == 0 && !s.has_identity) {
		r = courier_identity_create("reset", NULL);
	}
	if (r == 0 && s.bindings == 0) {
		r = courier_bind("example.edu", cred_r, sizeof(cred_r));
	}
	k_sleep(K_SECONDS(1));
	return r;
}

static int request(void)
{
	const struct courier_request req = {.code = COURIER_CODE_POST, .path = "diag/log"};
	struct courier_response response = {0};

	STRUCT_SECTION_FOREACH(courier_resource, r) {
		if (strcmp(r->path, "diag/log") == 0) {
			uint8_t code = r->handler(&req, &response, r->user_data);

			return (code >> 5) * 100 + (code & 31);
		}
	}
	return -ENOENT;
}

static int fill(void)
{
	static uint8_t large[400];
	uint32_t id;
	int n = 0;

	while (courier_send(0, COURIER_CODE_POST, "x", COURIER_FORMAT_NONE, large, sizeof(large), 0,
			    &id) == 0) {
		n++;
	}
	return n;
}

static int trial(bool own)
{
	static const uint8_t other[20] = {1};

	if (own) {
		diag_trial_start();
		return 0;
	}
	return courier_data_store(CONFIG_DOVECAVE_DIAGNOSTICS_DATA_ID + 10, other, sizeof(other));
}

static int step(const char *name, const char *value)
{
	struct dovecave_diagnostics_status s;
	int r;

	if (strcmp(name, "cut") == 0) {
		cut_after = (uint32_t)atoi(value);
	} else if (strcmp(name, "answers") == 0) {
		answers = value;
	} else if (strcmp(name, "real") == 0) {
		real = true;
	} else if (strcmp(name, "crash") == 0) {
		crash(value);
	} else if (strcmp(name, "start") == 0) {
		return start();
	} else if (strcmp(name, "sleep") == 0) {
		k_sleep(K_SECONDS(atoi(value)));
	} else if (strcmp(name, "log") == 0) {
		for (int i = 0; i < atoi(value); i++) {
			LOG_WRN("line %d of the test with some more text", i);
		}
	} else if (strcmp(name, "trial") == 0) {
		return trial(strcmp(value, "own") == 0);
	} else if (strcmp(name, "fill") == 0) {
		return fill();
	} else if (strcmp(name, "on") == 0 || strcmp(name, "off") == 0) {
		return dovecave_diagnostics_enable(name[1] == 'n');
	} else if (strcmp(name, "send-log") == 0) {
		return dovecave_diagnostics_log_send();
	} else if (strcmp(name, "request") == 0) {
		return request();
	} else if (strcmp(name, "status") == 0) {
		r = dovecave_diagnostics_status(&s);
		printk("state %u %u %u %u\n", s.dropped, s.waiting, s.credits, s.enabled);
		return r;
	} else {
		return -EINVAL;
	}
	return 0;
}

int main(void)
{
	char **argv;
	int argc;

	native_get_test_cmd_line_args(&argc, &argv);
	flash_simulator_set_callbacks(PARTITION_DEVICE(storage_partition), &flash_cb);
	k_thread_name_set(k_current_get(), "life \x01");
	for (int i = 0; i < argc; i++) {
		char *value = strchr(argv[i], '=');

		if (value != NULL) {
			*value++ = '\0';
		}
		printk("step %s %d\n", argv[i], step(argv[i], value));
	}
	printk("written %u\n", written);
	posix_exit(0);
	return 0;
}
