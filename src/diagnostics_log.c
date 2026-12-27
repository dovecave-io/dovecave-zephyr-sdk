/*
 * Dovecave diagnostics: a backend of the Zephyr logging that keeps the last lines in the RAM region.
 *
 * The backend runs in the logging thread, and in the fatal error handler after LOG_PANIC(). It
 * writes a line behind the text and then changes the position with one write. A crash between both
 * leaves the old text.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/logging/log_output.h>
#include <zephyr/sys/cbprintf.h>
#include <zephyr/sys/printk.h>

#include "diagnostics.h"

#define SIZE CONFIG_DOVECAVE_DIAGNOSTICS_LOG_SIZE

/* Position: 12 bits start, 12 bits length, 8 bits check. */
BUILD_ASSERT(SIZE < BIT(12) && SIZE > DIAG_LINE_MAX);

/* A start holds the recorder until diagnostics_capture.c knows whether a report needs the text. */
static bool hold = true;

static uint32_t position(uint32_t start, uint32_t len)
{
	uint32_t v = start | (len << 12);

	return v | ((~(v ^ (v >> 8) ^ (v >> 16)) & 0xffU) << 24);
}

/* The image that wrote the text can have another size of the ring. */
void diag_log_text(struct diag_text *text)
{
	const struct diag_region *r = diag_region_get();
	uint32_t p = r == NULL ? 0 : r->log_position;
	uint32_t start = p & 0xfffU;
	uint32_t len = (p >> 12) & 0xfffU;

	*text = (struct diag_text){0};
	if (r != NULL && p == position(start, len) && start < r->log_size && len <= r->log_size &&
	    r->log_size <= DT_REG_SIZE(DT_CHOSEN(dovecave_diagnostics)) - DIAG_HEAD) {
		*text = (struct diag_text){r->log, r->log_size, start, len};
	}
}

/* The logging thread can be in the middle of append(). Both therefore hold the interrupts. */
void diag_log_clear(void)
{
	struct diag_region *r = diag_region_get();
	unsigned int key = irq_lock();

	if (r != NULL) {
		r->log_position = position(0, 0);
		r->log_size = SIZE;
		memset(r->log, 0, SIZE);
	}
	irq_unlock(key);
}

void diag_log_hold(bool on)
{
	hold = on;
}

static void append(const char *line, size_t len)
{
	struct diag_region *r = diag_region_get();
	struct diag_text t;
	unsigned int key = irq_lock();

	diag_log_text(&t);
	/* Somebody can have changed the switch since the start of process(). */
	if (t.size != SIZE || !diag_recording()) {
		irq_unlock(key);
		return;
	}
	/* Leaves out whole lines at the start until the new one fits. */
	while (t.len + len > SIZE) {
		size_t line_len = 1;

		while (line_len < t.len && t.ring[(t.start + line_len - 1) % SIZE] != '\n') {
			line_len++;
		}
		t.start = (t.start + line_len) % SIZE;
		t.len -= line_len;
	}
	r->log_position = position(t.start, t.len);
	compiler_barrier();
	for (size_t i = 0; i < len; i++) {
		r->log[(t.start + t.len + i) % SIZE] = line[i];
	}
	compiler_barrier();
	r->log_position = position(t.start, t.len + len);
	irq_unlock(key);
}

struct line {
	char text[DIAG_LINE_MAX];
	size_t len;
	/* Line ends at the end of a message are left out. */
	size_t ends;
};

static void add(struct line *l, char c)
{
	/* One byte stays free for the line end. */
	if (l->len < sizeof(l->text) - 1) {
		l->text[l->len++] = c;
	}
}

static int on_char(int c, void *ctx)
{
	struct line *l = ctx;

	if (c == '\n' || c == '\r') {
		l->ends++;
		return 0;
	}
	for (; l->ends > 0; l->ends--) {
		add(l, '?');
	}
	add(l, diag_printable((char)c));
	/* Not c: on x86 a byte above 0x7f is negative, and a negative result ends the output. */
	return 0;
}

static void process(const struct log_backend *const backend, union log_msg_generic *msg)
{
	/* The logging thread has a small stack. Only one context writes at a time. */
	static struct line line;
	static const char levels[] = {'?', 'E', 'W', 'I', 'D'};
	uint8_t level = log_msg_get_level(&msg->log);
	int16_t source = log_msg_get_source_id(&msg->log);
	const char *name = source < 0 ? NULL
				      : log_source_name_get(log_msg_get_domain(&msg->log), source);
	uint64_t ms = log_output_timestamp_to_us(log_msg_get_timestamp(&msg->log)) / 1000U;
	uint8_t *package;
	size_t len;

	ARG_UNUSED(backend);
	/* Level 0 is a printk() without a module. The record has the content of the messages of the
	 * kernel ("os") in short form.
	 */
	if (hold || !diag_recording() || level == LOG_LEVEL_NONE ||
	    level > CONFIG_DOVECAVE_DIAGNOSTICS_LOG_LEVEL || (name != NULL && strcmp(name, "os") == 0)) {
		return;
	}
	(void)snprintk(line.text, sizeof(line.text), "%u.%03u %c %s: ", (uint32_t)(ms / 1000U),
		       (uint32_t)(ms % 1000U), levels[level], name == NULL ? "?" : name);
	line.len = strlen(line.text);
	line.ends = 0;
	/* Only the text. The data of LOG_HEXDUMP_* is a separate field of the message. */
	package = log_msg_get_package(&msg->log, &len);
	if (len > 0) {
		(void)cbpprintf(on_char, &line, package);
	}
	line.text[line.len++] = '\n';
	append(line.text, line.len);
}

static void panic(const struct log_backend *const backend)
{
	/* The backend always works without the kernel. */
	ARG_UNUSED(backend);
}

static const struct log_backend_api api = {
	.process = process,
	.panic = panic,
};
LOG_BACKEND_DEFINE(dovecave_diagnostics_backend, api, true);
