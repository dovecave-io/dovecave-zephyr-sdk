/*
 * Messages of the Dovecave device contract. See contract.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <math.h>
#include <string.h>

#include "contract.h"

enum { UINT = 0, NINT = 1, BYTES = 2, TEXT = 3, ARRAY = 4, MAP = 5, TAG = 6, SIMPLE = 7 };

/* Levels of nested values that the decoder skips. */
#define DEPTH_MAX 8

/* --- Encoder ------------------------------------------------------------------------------- */

struct writer {
	uint8_t *data;
	size_t cap, len;
	bool failed;
};

static void put(struct writer *w, const void *data, size_t len)
{
	if (w->failed || len > w->cap - w->len) {
		w->failed = true;
		return;
	}
	if (len > 0) {
		memcpy(w->data + w->len, data, len);
	}
	w->len += len;
}

/* Head of an item in its shortest form. */
static void head(struct writer *w, unsigned int major, uint64_t v)
{
	uint8_t b[9];
	size_t n = v < 24 ? 0 : v <= UINT8_MAX ? 1 : v <= UINT16_MAX ? 2 : v <= UINT32_MAX ? 4 : 8;
	uint8_t info = n == 0 ? (uint8_t)v : n == 1 ? 24 : n == 2 ? 25 : n == 4 ? 26 : 27;

	b[0] = (uint8_t)(major << 5 | info);
	for (size_t i = 0; i < n; i++) {
		b[1 + i] = (uint8_t)(v >> (8 * (n - 1 - i)));
	}
	put(w, b, 1 + n);
}

static void put_int(struct writer *w, int64_t v)
{
	if (v < 0) {
		head(w, NINT, (uint64_t)(-1 - v));
	} else {
		head(w, UINT, (uint64_t)v);
	}
}

static void put_bytes(struct writer *w, unsigned int major, const void *data, size_t len)
{
	head(w, major, len);
	put(w, data, len);
}

static void key_uint(struct writer *w, unsigned int key, uint64_t v)
{
	head(w, UINT, key);
	head(w, UINT, v);
}

static int finish(const struct writer *w)
{
	return w->failed ? -1 : (int)w->len;
}

int dc_encode_hello(uint8_t *out, size_t cap, const struct dc_hello *h)
{
	struct writer w = {.data = out, .cap = cap};
	size_t version_len = strlen(h->fw_version);

	if (version_len < 1 || version_len > DC_VERSION_MAX ||
	    (h->reset > DC_RESET_UPDATE && h->reset != DC_RESET_UNKNOWN)) {
		return -1;
	}
	head(&w, MAP, h->has_uptime ? 10 : 9);
	key_uint(&w, 1, 1);
	head(&w, UINT, 2);
	put_bytes(&w, BYTES, h->enrolment_id, DC_ID_LEN);
	head(&w, UINT, 3);
	put_bytes(&w, BYTES, h->class_id, DC_ID_LEN);
	head(&w, UINT, 4);
	put_bytes(&w, TEXT, h->fw_version, version_len);
	key_uint(&w, 5, h->fw_sequence);
	head(&w, UINT, 6);
	put_bytes(&w, BYTES, h->fw_digest, DC_DIGEST_LEN);
	key_uint(&w, 7, h->boot);
	key_uint(&w, 8, h->reset);
	key_uint(&w, 9, h->config_version);
	if (h->has_uptime) {
		key_uint(&w, 10, h->uptime_s);
	}
	return finish(&w);
}

static bool channel_ok(const char *name)
{
	size_t len = strlen(name);

	if (len < 1 || len > DC_CHANNEL_MAX || name[0] < 'a' || name[0] > 'z') {
		return false;
	}
	for (size_t i = 1; i < len; i++) {
		char c = name[i];

		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
			return false;
		}
	}
	return true;
}

static bool in_order(const char *a, const char *b)
{
	size_t la = strlen(a), lb = strlen(b);

	return la != lb ? la < lb : strcmp(a, b) < 0;
}

static void put_value(struct writer *w, const struct dovecave_value *v)
{
	switch (v->type) {
	case DOVECAVE_INT:
		put_int(w, v->i);
		break;
	case DOVECAVE_FLOAT: {
		uint32_t bits;
		uint8_t b[5] = {0xfa};

		if (!isfinite(v->f)) {
			w->failed = true;
			return;
		}
		memcpy(&bits, &v->f, sizeof(bits));
		for (size_t i = 0; i < 4; i++) {
			b[1 + i] = (uint8_t)(bits >> (24 - 8 * i));
		}
		put(w, b, sizeof(b));
		break;
	}
	case DOVECAVE_BOOL:
		head(w, SIMPLE, v->i != 0 ? 21 : 20);
		break;
	case DOVECAVE_TEXT:
		if (strlen(v->text) > DC_TEXT_MAX) {
			w->failed = true;
			return;
		}
		put_bytes(w, TEXT, v->text, strlen(v->text));
		break;
	default:
		w->failed = true;
	}
}

int dc_encode_telemetry(uint8_t *out, size_t cap, uint32_t boot, const struct dc_record *records,
			size_t count)
{
	struct writer w = {.data = out, .cap = cap};

	if (count < 1 || count > DC_RECORDS_MAX) {
		return -1;
	}
	head(&w, MAP, 2);
	key_uint(&w, 1, boot);
	head(&w, UINT, 3);
	head(&w, ARRAY, count);
	for (size_t i = 0; i < count; i++) {
		const struct dc_record *r = &records[i];

		if (r->seq == 0 || (i > 0 && r->seq <= records[i - 1].seq) || r->count < 1 ||
		    r->count > DC_VALUES_MAX) {
			return -1;
		}
		head(&w, ARRAY, 3);
		head(&w, UINT, r->seq);
		head(&w, UINT, r->age_s);
		head(&w, MAP, r->count);
		for (size_t j = 0; j < r->count; j++) {
			const struct dovecave_value *v = &r->values[j];

			if (!channel_ok(v->channel) ||
			    (j > 0 && !in_order(r->values[j - 1].channel, v->channel))) {
				return -1;
			}
			put_bytes(&w, TEXT, v->channel, strlen(v->channel));
			put_value(&w, v);
		}
	}
	return finish(&w);
}

int dc_encode_state(uint8_t *out, size_t cap, uint32_t boot, uint32_t seq, uint32_t code,
		    const uint8_t *detail, size_t detail_len)
{
	struct writer w = {.data = out, .cap = cap};

	if (detail_len > DC_DETAIL_MAX) {
		return -1;
	}
	head(&w, MAP, detail_len > 0 ? 4 : 3);
	key_uint(&w, 1, boot);
	key_uint(&w, 2, seq);
	key_uint(&w, 3, code);
	if (detail_len > 0) {
		head(&w, UINT, 4);
		put_bytes(&w, BYTES, detail, detail_len);
	}
	return finish(&w);
}

int dc_encode_uint(uint8_t *out, size_t cap, uint64_t value)
{
	struct writer w = {.data = out, .cap = cap};

	head(&w, UINT, value);
	return finish(&w);
}

int dc_encode_config_answer(uint8_t *out, size_t cap, uint64_t version, int32_t reason)
{
	struct writer w = {.data = out, .cap = cap};

	head(&w, MAP, reason != 0 ? 3 : 2);
	key_uint(&w, 1, version);
	key_uint(&w, 2, reason != 0 ? 1 : 0);
	if (reason != 0) {
		head(&w, UINT, 3);
		put_int(&w, reason);
	}
	return finish(&w);
}

/* --- Decoder ------------------------------------------------------------------------------- */

struct reader {
	const uint8_t *data;
	size_t len, pos;
};

/* Reads a head. Refuses indefinite lengths and integers that are not in their shortest form. */
static bool read_head(struct reader *r, unsigned int *major, unsigned int *info, uint64_t *v)
{
	static const uint64_t least[] = {24, UINT8_MAX + 1, UINT16_MAX + 1, 1ULL << 32};
	size_t n;

	if (r->pos >= r->len) {
		return false;
	}
	*major = r->data[r->pos] >> 5;
	*info = r->data[r->pos++] & 0x1f;
	*v = *info;
	if (*info < 24) {
		return true;
	}
	if (*info > 27) {
		return false;
	}
	n = (size_t)1 << (*info - 24);
	if (n > r->len - r->pos) {
		return false;
	}
	*v = 0;
	for (size_t i = 0; i < n; i++) {
		*v = *v << 8 | r->data[r->pos++];
	}
	/* The bits of a floating point number have no shortest form here. */
	return *major == SIMPLE ? *info != 24 : *v >= least[*info - 24];
}

static bool read_uint(struct reader *r, uint64_t *v)
{
	unsigned int major, info;

	return read_head(r, &major, &info, v) && major == UINT;
}

/* Reads a byte string or a text. The result points into the message. */
static bool read_bytes(struct reader *r, unsigned int type, const uint8_t **data, size_t *len)
{
	unsigned int major, info;
	uint64_t v;

	if (!read_head(r, &major, &info, &v) || major != type || v > r->len - r->pos) {
		return false;
	}
	*data = r->data + r->pos;
	*len = (size_t)v;
	r->pos += (size_t)v;
	return true;
}

static bool skip(struct reader *r, unsigned int depth)
{
	unsigned int major, info;
	uint64_t v;

	if (depth == 0 || !read_head(r, &major, &info, &v)) {
		return false;
	}
	switch (major) {
	case BYTES:
	case TEXT:
		if (v > r->len - r->pos) {
			return false;
		}
		r->pos += (size_t)v;
		return true;
	case ARRAY:
	case MAP:
		/* An item has at least one byte. This also limits the loop. */
		if (v > r->len - r->pos) {
			return false;
		}
		for (uint64_t i = 0; i < (major == MAP ? 2 * v : v); i++) {
			if (!skip(r, depth - 1)) {
				return false;
			}
		}
		return true;
	case TAG:
		return skip(r, depth - 1);
	case SIMPLE:
		return info >= 20;
	default:
		return true;
	}
}

struct map {
	struct reader r;
	uint64_t left, last;
	bool started;
};

static bool map_open(struct map *m, const uint8_t *data, size_t len)
{
	unsigned int major, info;

	*m = (struct map){.r = {.data = data, .len = len}};
	return read_head(&m->r, &major, &info, &m->left) && major == MAP;
}

/* The keys are integers in ascending order. */
static bool map_key(struct map *m, uint64_t *key)
{
	if (!read_uint(&m->r, key) || (m->started && *key <= m->last)) {
		return false;
	}
	m->started = true;
	m->last = *key;
	m->left--;
	return true;
}

static bool map_end(const struct map *m)
{
	return m->r.pos == m->r.len;
}

bool dc_well_formed(const uint8_t *data, size_t len)
{
	struct map m;
	uint64_t key;

	if (!map_open(&m, data, len)) {
		return false;
	}
	while (m.left > 0) {
		if (!map_key(&m, &key) || !skip(&m.r, DEPTH_MAX)) {
			return false;
		}
	}
	return map_end(&m);
}

bool dc_decode_hello_answer(const uint8_t *data, size_t len, struct dc_hello_answer *out)
{
	struct dc_hello_answer a = {0};
	struct map m;
	uint64_t key, v;

	if (!map_open(&m, data, len)) {
		return false;
	}
	while (m.left > 0) {
		if (!map_key(&m, &key)) {
			return false;
		}
		if (key == 1) {
			if (!read_uint(&m.r, &a.time)) {
				return false;
			}
			a.has_time = true;
		} else if (key == 2) {
			if (!read_uint(&m.r, &v) || v > UINT32_MAX) {
				return false;
			}
			a.has_interval = true;
			a.interval_s = (uint32_t)v;
		} else if (!skip(&m.r, DEPTH_MAX)) {
			return false;
		}
	}
	if (!map_end(&m)) {
		return false;
	}
	*out = a;
	return true;
}

bool dc_decode_config(const uint8_t *data, size_t len, struct dc_config *out)
{
	struct dc_config c = {0};
	bool has_version = false, has_content = false;
	struct map m;
	uint64_t key;

	if (!map_open(&m, data, len)) {
		return false;
	}
	while (m.left > 0) {
		bool ok;

		if (!map_key(&m, &key)) {
			return false;
		}
		if (key == 1) {
			ok = has_version = read_uint(&m.r, &c.version);
		} else if (key == 2) {
			ok = has_content = read_bytes(&m.r, BYTES, &c.content, &c.content_len) &&
					   c.content_len <= DC_CONFIG_MAX;
		} else {
			ok = skip(&m.r, DEPTH_MAX);
		}
		if (!ok) {
			return false;
		}
	}
	if (!map_end(&m) || !has_version || !has_content) {
		return false;
	}
	*out = c;
	return true;
}

bool dc_decode_command(const uint8_t *data, size_t len, struct dc_command *out)
{
	uint64_t key, command = 0, seconds = DC_IDENTIFY_DEFAULT;
	struct map m;

	if (!map_open(&m, data, len)) {
		return false;
	}
	while (m.left > 0) {
		bool ok;

		if (!map_key(&m, &key)) {
			return false;
		}
		if (key == 1) {
			ok = read_uint(&m.r, &command);
		} else if (key == 2) {
			ok = read_uint(&m.r, &seconds) && seconds <= DC_IDENTIFY_MAX_S;
		} else {
			ok = skip(&m.r, DEPTH_MAX);
		}
		if (!ok) {
			return false;
		}
	}
	if (!map_end(&m) || command < DC_IDENTIFY || command > DC_REPORT) {
		return false;
	}
	out->command = (enum dc_command_code)command;
	out->seconds = (uint32_t)seconds;
	return true;
}

int32_t dc_product_config(const uint8_t *content, size_t len, uint32_t *interval_s)
{
	static const char name[] = "interval_s";
	uint64_t interval = DC_INTERVAL_DEFAULT_S;
	unsigned int major, info;
	uint64_t entries;
	struct reader r = {.data = content, .len = len};
	/* A first pass finds malformed content also after an unknown name. */
	struct reader all = r;

	if (!skip(&all, DEPTH_MAX) || all.pos != len || !read_head(&r, &major, &info, &entries) ||
	    major != MAP) {
		return DC_REASON_MALFORMED;
	}
	if (entries == 0) {
		*interval_s = DC_INTERVAL_DEFAULT_S;
		return 0;
	}
	const uint8_t *key;
	size_t key_len;

	if (!read_bytes(&r, TEXT, &key, &key_len) || key_len != sizeof(name) - 1 ||
	    memcmp(key, name, key_len) != 0) {
		return DC_REASON_NAME;
	}
	if (!read_uint(&r, &interval) || interval < DC_INTERVAL_MIN_S ||
	    interval > DC_INTERVAL_MAX_S) {
		return DC_REASON_VALUE;
	}
	/* This product has one name. */
	if (entries > 1) {
		return DC_REASON_NAME;
	}
	*interval_s = (uint32_t)interval;
	return 0;
}
