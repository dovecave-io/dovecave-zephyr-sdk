/*
 * Dovecave diagnostics: crash and log messages in deterministic CBOR (RFC 8949, Section 4.2.1), and
 * the division of a log text. No kernel function and no state, so a test can compare the output
 * with tests/diagnostics/vectors.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include <zephyr/sys/util.h>

#include "diagnostics.h"

struct writer {
	uint8_t *out;
	size_t cap;
	size_t len;
	bool full;
};

static void put(struct writer *w, const void *data, size_t len)
{
	if (w->full || len > w->cap - w->len) {
		w->full = true;
		return;
	}
	memcpy(&w->out[w->len], data, len);
	w->len += len;
}

enum { UINT = 0, BYTES = 2, TEXT = 3, ARRAY = 4, MAP = 5 };

static void head(struct writer *w, uint8_t major, uint32_t n)
{
	uint8_t b[5] = {(uint8_t)(major << 5)};
	size_t bytes = n < 24 ? 0 : n <= UINT8_MAX ? 1 : n <= UINT16_MAX ? 2 : 4;

	/* 24, 25 and 26 announce 1, 2 and 4 bytes. */
	b[0] |= bytes == 0 ? n : 24 + bytes / 2;
	for (size_t i = 0; i < bytes; i++) {
		b[1 + i] = (uint8_t)(n >> (8 * (bytes - 1 - i)));
	}
	put(w, b, 1 + bytes);
}

static void number(struct writer *w, uint8_t key, uint32_t n)
{
	head(w, UINT, key);
	head(w, UINT, n);
}

static void string(struct writer *w, uint8_t key, uint8_t major, const void *data, size_t len)
{
	head(w, UINT, key);
	head(w, major, len);
	put(w, data, len);
}

static void numbers(struct writer *w, uint8_t key, const uint32_t *n, size_t count)
{
	head(w, UINT, key);
	head(w, ARRAY, count);
	for (size_t i = 0; i < count; i++) {
		head(w, UINT, n[i]);
	}
}

static size_t text_len(const char *text, size_t max)
{
	const char *end = memchr(text, '\0', max);

	return end == NULL ? max : (size_t)(end - text);
}

/* Keys 1 to 4 are the same in both messages. */
static void start(struct writer *w, size_t entries, const uint8_t *id,
		  const struct diag_image *image)
{
	head(w, MAP, entries);
	number(w, 1, 1);
	string(w, 2, BYTES, id, DIAG_REPORT_ID);
	string(w, 3, BYTES, image->build_id, image->build_id_len);
	string(w, 4, TEXT, image->version, text_len(image->version, DIAG_VERSION_MAX));
}

size_t diag_encode_crash(uint8_t *out, size_t cap, const uint8_t id[DIAG_REPORT_ID],
			 const struct diag_crash *crash, const struct diag_trace *trace)
{
	struct writer w = {.out = out, .cap = cap};
	uint32_t present = crash->present;

	WRITE_BIT(present, DIAG_KEY_TRACE, trace->count > 0);
	start(&w, 5 + POPCOUNT(present), id, &crash->image);
	number(&w, 5, crash->kind);
	if ((present & BIT(DIAG_KEY_REASON)) != 0) {
		number(&w, DIAG_KEY_REASON, crash->reason);
	}
	if ((present & BIT(DIAG_KEY_UPTIME)) != 0) {
		number(&w, DIAG_KEY_UPTIME, crash->uptime_s);
	}
	if ((present & BIT(DIAG_KEY_THREAD)) != 0) {
		string(&w, DIAG_KEY_THREAD, TEXT, crash->thread,
		       text_len(crash->thread, DIAG_THREAD_MAX));
	}
	if ((present & BIT(DIAG_KEY_TRACE)) != 0) {
		numbers(&w, DIAG_KEY_TRACE, trace->address, MIN(trace->count, DIAG_TRACE_MAX));
	}
	if ((present & BIT(DIAG_KEY_REGISTERS)) != 0) {
		numbers(&w, DIAG_KEY_REGISTERS, crash->registers, ARRAY_SIZE(crash->registers));
	}
	if ((present & BIT(DIAG_KEY_FLAGS)) != 0) {
		number(&w, DIAG_KEY_FLAGS, crash->flags);
	}
	if ((present & BIT(DIAG_KEY_CODE)) != 0) {
		number(&w, DIAG_KEY_CODE, crash->code);
	}
	if ((present & BIT(DIAG_KEY_DROPPED)) != 0) {
		number(&w, DIAG_KEY_DROPPED, crash->dropped);
	}
	if ((present & BIT(DIAG_KEY_LOG_PARTS)) != 0) {
		number(&w, DIAG_KEY_LOG_PARTS, crash->log_parts);
	}
	return w.full ? 0 : w.len;
}

size_t diag_encode_log(uint8_t *out, size_t cap, const uint8_t id[DIAG_REPORT_ID],
		       const struct diag_image *image, const struct diag_log *log)
{
	struct writer w = {.out = out, .cap = cap};

	start(&w, 8, id, image);
	number(&w, 5, log->cause);
	number(&w, 6, log->part);
	number(&w, 7, log->parts);
	string(&w, 8, TEXT, log->text, log->text_len);
	return w.full ? 0 : w.len;
}

size_t diag_text_part(const struct diag_text *text, size_t from, char *out)
{
	size_t max = from < text->len ? MIN(text->len - from, DIAG_TEXT_MAX) : 0;
	size_t len = 0;

	for (size_t i = 0; i < max; i++) {
		char c = (char)text->ring[(text->start + from + i) % text->size];

		if (c == '\n') {
			len = i + 1;
		}
		if (out != NULL) {
			out[i] = c == '\n' ? c : diag_printable(c);
		}
	}
	if (len == 0 && max > 0) {
		/* No line has this length. The RAM lost a line end. */
		len = max;
		if (out != NULL) {
			out[len - 1] = '\n';
		}
	}
	return len;
}

uint8_t diag_text_parts(const struct diag_text *text, size_t *from)
{
	size_t parts = 0;
	size_t len;

	for (size_t at = 0; (len = diag_text_part(text, at, NULL)) > 0; at += len) {
		parts++;
	}
	*from = 0;
	for (; parts > DIAG_PARTS_MAX; parts--) {
		*from += diag_text_part(text, *from, NULL);
	}
	return (uint8_t)parts;
}
