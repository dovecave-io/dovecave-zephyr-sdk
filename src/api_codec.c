/*
 * Contents of calls and messages. See api_codec.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include <dovecave/description.h>

#include "api_codec.h"

enum { UNSIGNED = 0, NEGATIVE = 1, TEXT = 3, MAP = 5 };
#define CBOR_FALSE 0xf4
#define CBOR_TRUE  0xf5

static int64_t scale(const struct dc_api_field *f)
{
	int64_t s = 1;

	for (uint8_t i = 0; i < f->decimals; i++) {
		s *= 10;
	}
	return s;
}

/* One line of UTF-8 without control characters: U+0000 to U+001F and U+007F to U+009F. */
static bool is_text(const uint8_t *s, size_t len)
{
	size_t i = 0;

	while (i < len) {
		uint8_t b = s[i++];
		uint32_t c, least;
		int more;

		if (b < 0x80) {
			if (b < 0x20 || b == 0x7f) {
				return false;
			}
			continue;
		}
		if (b >= 0xc2 && b <= 0xdf) {
			more = 1;
			c = b & 0x1f;
			least = 0xa0;
		} else if (b >= 0xe0 && b <= 0xef) {
			more = 2;
			c = b & 0x0f;
			least = 0x800;
		} else if (b >= 0xf0 && b <= 0xf4) {
			more = 3;
			c = b & 0x07;
			least = 0x10000;
		} else {
			return false;
		}
		for (; more > 0; more--) {
			if (i == len || (s[i] & 0xc0) != 0x80) {
				return false;
			}
			c = c << 6 | (s[i++] & 0x3f);
		}
		if (c < least || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) {
			return false;
		}
	}
	return true;
}

/* --- Decoder --------------------------------------------------------------------------------- */

struct reader {
	const uint8_t *p;
	const uint8_t *end;
};

/* Reads the head of an item. Only the shortest form of the number is valid. */
static bool head(struct reader *r, int *major, uint64_t *n)
{
	uint8_t info;
	size_t bytes;

	if (r->p == r->end) {
		return false;
	}
	*major = *r->p >> 5;
	info = *r->p++ & 0x1f;
	if (info < 24) {
		*n = info;
		return true;
	}
	if (info > 27) {
		return false;
	}
	bytes = (size_t)1 << (info - 24);
	if ((size_t)(r->end - r->p) < bytes) {
		return false;
	}
	*n = 0;
	for (size_t i = 0; i < bytes; i++) {
		*n = *n << 8 | *r->p++;
	}
	return bytes == 1 ? *n >= 24 : *n >> (bytes * 4) != 0;
}

static bool decode_value(struct reader *r, const struct dc_api_field *f, uint8_t *to)
{
	int major;
	uint64_t n;
	int64_t v;

	if (f->type == DC_DESC_YES_NO) {
		bool on;

		if (r->p == r->end || (*r->p != CBOR_FALSE && *r->p != CBOR_TRUE)) {
			return false;
		}
		on = *r->p++ == CBOR_TRUE;
		memcpy(to, &on, sizeof(on));
		return true;
	}
	if (!head(r, &major, &n) || n > INT64_MAX) {
		return false;
	}
	v = major == NEGATIVE ? -1 - (int64_t)n : (int64_t)n;
	if (v < f->least || v > f->largest) {
		return false;
	}
	if (f->type == DC_DESC_TEXT) {
		/* The structure is zero, so the text has its end. */
		if (major != TEXT || (uint64_t)(r->end - r->p) < n || !is_text(r->p, (size_t)n)) {
			return false;
		}
		memcpy(to, r->p, (size_t)n);
		r->p += n;
		return true;
	}
	if (major != UNSIGNED && (major != NEGATIVE || f->type == DC_DESC_CHOICE)) {
		return false;
	}
	if (f->type == DC_DESC_CHOICE) {
		uint8_t small = (uint8_t)v;
		uint16_t medium = (uint16_t)v;
		uint32_t large = (uint32_t)v;

		memcpy(to, f->size == 1 ? (void *)&small : f->size == 2 ? (void *)&medium : &large,
		       f->size);
	} else if (f->type == DC_DESC_DECIMAL) {
		double d = (double)v / (double)scale(f);

		memcpy(to, &d, sizeof(d));
	} else {
		memcpy(to, &v, sizeof(v));
	}
	return true;
}

bool dc_api_decode(const struct dc_api_entry *entry, const uint8_t *data, size_t len, void *values)
{
	struct reader r = {.p = data, .end = data + len};
	uint8_t *out = values;
	uint64_t pairs, key;
	uint8_t next = 0;
	int major;

	memset(out, 0, entry->values_size);
	if (len == 0 || !head(&r, &major, &pairs) || major != MAP || pairs > entry->count) {
		return false;
	}
	for (; pairs > 0; pairs--) {
		const struct dc_api_field *f;

		if (!head(&r, &major, &key) || major != UNSIGNED || key <= next ||
		    key > entry->count) {
			return false;
		}
		/* A required field between two keys is missing. */
		for (; next < key - 1; next++) {
			if (entry->fields[next].has == DC_API_REQUIRED) {
				return false;
			}
		}
		f = &entry->fields[next++];
		if (!decode_value(&r, f, out + f->offset)) {
			return false;
		}
		if (f->has != DC_API_REQUIRED) {
			const bool has = true;

			memcpy(out + f->has, &has, sizeof(has));
		}
	}
	for (; next < entry->count; next++) {
		if (entry->fields[next].has == DC_API_REQUIRED) {
			return false;
		}
	}
	return r.p == r.end;
}

/* --- Encoder --------------------------------------------------------------------------------- */

struct writer {
	uint8_t *out;
	size_t cap;
	size_t len;
};

/* The length counts also without space. The caller compares it with cap at the end. */
static void put(struct writer *w, const void *data, size_t len)
{
	if (len <= w->cap && w->len <= w->cap - len) {
		memcpy(w->out + w->len, data, len);
	}
	w->len += len;
}

static void put_head(struct writer *w, int major, uint64_t n)
{
	uint8_t b[9];
	size_t bytes = n < 24 ? 0 : n <= UINT8_MAX ? 1 : n <= UINT16_MAX ? 2 : n <= UINT32_MAX ? 4 : 8;
	uint8_t info = bytes == 0   ? (uint8_t)n
		       : bytes == 1 ? 24
		       : bytes == 2 ? 25
		       : bytes == 4 ? 26
				    : 27;

	b[0] = (uint8_t)(major << 5 | info);
	for (size_t i = 0; i < bytes; i++) {
		b[1 + i] = (uint8_t)(n >> (8 * (bytes - 1 - i)));
	}
	put(w, b, 1 + bytes);
}

static bool encode_value(struct writer *w, const struct dc_api_field *f, const uint8_t *from)
{
	int64_t v;

	switch (f->type) {
	case DC_DESC_YES_NO: {
		bool on;

		memcpy(&on, from, sizeof(on));
		put(w, &(uint8_t){on ? CBOR_TRUE : CBOR_FALSE}, 1);
		return true;
	}
	case DC_DESC_TEXT: {
		const uint8_t *end = memchr(from, 0, (size_t)f->largest + 1);

		if (end == NULL || end - from < f->least || !is_text(from, (size_t)(end - from))) {
			return false;
		}
		put_head(w, TEXT, (uint64_t)(end - from));
		put(w, from, (size_t)(end - from));
		return true;
	}
	case DC_DESC_CHOICE: {
		uint8_t small;
		uint16_t medium;
		uint32_t large;

		if (f->size == 1) {
			memcpy(&small, from, 1);
			large = small;
		} else if (f->size == 2) {
			memcpy(&medium, from, 2);
			large = medium;
		} else {
			memcpy(&large, from, 4);
		}
		v = large;
		break;
	}
	case DC_DESC_DECIMAL: {
		double d;

		memcpy(&d, from, sizeof(d));
		d = d * (double)scale(f);
		d += d < 0 ? -0.5 : 0.5;
		/* The limits are below 10^15 + 1. Also false for "not a number". */
		if (!(d > -2e15 && d < 2e15)) {
			return false;
		}
		v = (int64_t)d;
		break;
	}
	default:
		memcpy(&v, from, sizeof(v));
		break;
	}
	if (v < f->least || v > f->largest) {
		return false;
	}
	if (v < 0) {
		put_head(w, NEGATIVE, (uint64_t)(-1 - v));
	} else {
		put_head(w, UNSIGNED, (uint64_t)v);
	}
	return true;
}

static bool present(const struct dc_api_field *f, const uint8_t *values)
{
	bool has = true;

	if (f->has != DC_API_REQUIRED) {
		memcpy(&has, values + f->has, sizeof(has));
	}
	return has;
}

int dc_api_encode(const struct dc_api_entry *entry, const void *values, uint8_t *out, size_t cap)
{
	struct writer w = {.out = out, .cap = cap};
	const uint8_t *in = values;
	uint8_t pairs = 0;

	for (uint8_t i = 0; i < entry->count; i++) {
		pairs += present(&entry->fields[i], in) ? 1 : 0;
	}
	put_head(&w, MAP, pairs);
	for (uint8_t i = 0; i < entry->count; i++) {
		const struct dc_api_field *f = &entry->fields[i];

		if (present(f, in)) {
			put_head(&w, UNSIGNED, i + 1U);
			if (!encode_value(&w, f, in + f->offset)) {
				return -(i + 1);
			}
		}
	}
	return w.len <= cap ? (int)w.len : DC_API_NO_SPACE;
}
