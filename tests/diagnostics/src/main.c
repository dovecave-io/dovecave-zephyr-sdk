/*
 * The messages against tests/diagnostics/vectors, the division of a log and the log recorder.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

#include <courier/courier_rs.h>
#include <dovecave/diagnostics.h>

#include "diagnostics.h"

LOG_MODULE_REGISTER(recorder, LOG_LEVEL_DBG);

struct crash_vector {
	const char *name;
	size_t size;
	uint8_t bytes[DIAG_PAYLOAD_MAX];
	uint8_t id[DIAG_REPORT_ID];
	struct diag_crash crash;
	struct diag_trace trace;
};
struct log_vector {
	const char *name;
	size_t size;
	uint8_t bytes[DIAG_PAYLOAD_MAX];
	uint8_t id[DIAG_REPORT_ID];
	struct diag_image image;
	struct diag_log log;
};
struct split_vector {
	const char *name;
	const char *text;
	size_t count;
	const char *parts[DIAG_PARTS_MAX];
};
#include "vectors.h"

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

ZTEST(diagnostics, test_messages)
{
	static uint8_t out[DIAG_PAYLOAD_MAX];

	for (size_t i = 0; i < ARRAY_SIZE(crashes); i++) {
		const struct crash_vector *v = &crashes[i];

		zassert_equal(diag_encode_crash(out, sizeof(out), v->id, &v->crash, &v->trace),
			      v->size, "%s", v->name);
		zassert_mem_equal(out, v->bytes, v->size, "%s", v->name);
		/* A buffer that is too small gives no message. */
		for (size_t cap = 0; cap < v->size; cap++) {
			zassert_equal(diag_encode_crash(out, cap, v->id, &v->crash, &v->trace), 0);
		}
	}
	for (size_t i = 0; i < ARRAY_SIZE(logs); i++) {
		const struct log_vector *v = &logs[i];

		zassert_equal(diag_encode_log(out, sizeof(out), v->id, &v->image, &v->log), v->size,
			      "%s", v->name);
		zassert_mem_equal(out, v->bytes, v->size, "%s", v->name);
		zassert_equal(diag_encode_log(out, v->size - 1, v->id, &v->image, &v->log), 0);
	}
}

/* The text at each position of a ring, so that lines and parts go over its end. */
ZTEST(diagnostics, test_division)
{
	static uint8_t ring[4000];
	static char part[DIAG_TEXT_MAX];

	for (size_t i = 0; i < ARRAY_SIZE(splits); i++) {
		const struct split_vector *v = &splits[i];
		size_t len = strlen(v->text);

		zassert_true(len <= sizeof(ring));
		for (size_t start = 0; start < sizeof(ring); start += 37) {
			struct diag_text t = {ring, sizeof(ring), start, len};
			size_t at;

			for (size_t k = 0; k < len; k++) {
				ring[(start + k) % sizeof(ring)] = v->text[k];
			}
			zassert_equal(diag_text_parts(&t, &at), v->count, "%s", v->name);
			for (size_t k = 0; k < v->count; k++) {
				size_t n = diag_text_part(&t, at, part);

				zassert_equal(n, strlen(v->parts[k]), "%s %zu", v->name, k);
				zassert_mem_equal(part, v->parts[k], n);
				at += n;
			}
			zassert_equal(diag_text_part(&t, at, part), 0);
		}
	}
}

/* A text with damage: no line end, bytes that are no text. */
ZTEST(diagnostics, test_division_of_damaged_text)
{
	static uint8_t ring[1000];
	static char part[DIAG_TEXT_MAX];
	struct diag_text t = {ring, sizeof(ring), 990, sizeof(ring)};
	size_t at;

	memset(ring, 0xe4, sizeof(ring));
	zassert_equal(diag_text_parts(&t, &at), 3);
	zassert_equal(diag_text_part(&t, at, part), DIAG_TEXT_MAX);
	zassert_equal(part[0], '?');
	zassert_equal(part[DIAG_TEXT_MAX - 1], '\n');
}

static size_t recorded(char *out, size_t cap)
{
	struct diag_text t;

	while (log_buffered_cnt() > 0) {
		k_sleep(K_MSEC(10));
	}
	k_sleep(K_MSEC(10));
	diag_log_text(&t);
	zassert_true(t.len < cap);
	for (size_t i = 0; i < t.len; i++) {
		out[i] = (char)t.ring[(t.start + i) % t.size];
	}
	out[t.len] = '\0';
	return t.len;
}

ZTEST(diagnostics, test_recorder)
{
	static char text[2048];
	static const uint8_t key[] = {0x4b, 0x45, 0x59, 0x21};
	char wide[400];
	size_t len;

	diag_log_clear();
	LOG_WRN("warning %d of %s", 1, "one");
	LOG_INF("information");
	LOG_DBG("debug");
	LOG_HEXDUMP_ERR(key, sizeof(key), "dump");
	LOG_ERR("umlaut \xc3\xa4, tab \t, two\nlines, escape \x1b[1m\n");
	LOG_RAW("raw");
	printk("printk\n");
	(void)recorded(text, sizeof(text));
	printf("%s", text);
	zassert_not_null(strstr(text, " W recorder: warning 1 of one\n"));
	zassert_is_null(strstr(text, "information"));
	zassert_is_null(strstr(text, "debug"));
	zassert_not_null(strstr(text, " E recorder: dump\n"));
	zassert_is_null(strstr(text, "4b"));
	zassert_is_null(strstr(text, "KEY"));
	zassert_not_null(strstr(text, " E recorder: umlaut ??, tab ?, two?lines, escape ?[1m\n"));
	zassert_is_null(strstr(text, "raw"));
	zassert_is_null(strstr(text, "printk"));

	/* A long line is cut to 160 bytes with its end. */
	diag_log_clear();
	memset(wide, 'w', sizeof(wide));
	wide[sizeof(wide) - 1] = '\0';
	LOG_ERR("%s", wide);
	zassert_equal(recorded(text, sizeof(text)), DIAG_LINE_MAX);
	zassert_equal(text[DIAG_LINE_MAX - 1], '\n');

	/* The ring keeps the newest lines, and only whole ones. */
	diag_log_clear();
	for (int i = 0; i < 500; i++) {
		LOG_WRN("line %d %.*s", i, i % 90, wide);
		k_sleep(K_MSEC(1));
	}
	len = recorded(text, sizeof(text));
	zassert_between_inclusive(len, 1024 - DIAG_LINE_MAX, 1024);
	zassert_equal(text[len - 1], '\n');
	zassert_not_null(strstr(text, "line 499 "));
	for (char *line = strtok(text, "\n"); line != NULL; line = strtok(NULL, "\n")) {
		zassert_not_null(strstr(line, " W recorder: line "), "%s", line);
		zassert_true(strlen(line) < DIAG_LINE_MAX);
	}

	/* Switched off. */
	diag_record(false);
	diag_log_clear();
	LOG_ERR("off");
	zassert_equal(recorded(text, sizeof(text)), 0);
	diag_record(true);
}

/* A position that the RAM does not have after a loss of power, or that another image wrote. */
ZTEST(diagnostics, test_damaged_ring)
{
	struct diag_region *r = diag_region_get();
	struct diag_text t;
	unsigned int accepted = 0;

	for (uint32_t i = 0; i < 100000; i++) {
		r->log_position = i * 2654435761U;
		r->log_size = (i % 3 == 0) ? 1024 : i * 40503U;
		diag_log_text(&t);
		if (t.len > 0) {
			accepted++;
			zassert_true(t.size <= 4096 - DIAG_HEAD && t.start < t.size && t.len <= t.size);
		}
	}
	zassert_true(accepted < 1000, "%u", accepted);
	diag_log_clear();
	diag_log_text(&t);
	zassert_equal(t.len, 0);
}

ZTEST(diagnostics, test_before_start)
{
	struct dovecave_diagnostics_status s;

	zassert_equal(dovecave_diagnostics_status(NULL), -EINVAL);
	zassert_equal(dovecave_diagnostics_status(&s), -EAGAIN);
	zassert_equal(dovecave_diagnostics_enable(false), -EAGAIN);
	zassert_equal(dovecave_diagnostics_log_send(), -EAGAIN);
}

ZTEST_SUITE(diagnostics, NULL, NULL, NULL, NULL, NULL);
