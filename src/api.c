/*
 * Functions and messages of the product (dovecave/api.h).
 *
 * A function runs in the Courier thread. A message goes into the queue of Courier, which is in the
 * flash memory. Courier removes it there with every answer, also with "not stored" and "too many
 * messages". So the SDK keeps a copy in the RAM and sends it again after such an answer.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <dovecave/api.h>

#include "api_codec.h"
#include "internal.h"

LOG_MODULE_DECLARE(dovecave, CONFIG_DOVECAVE_LOG_LEVEL);

/* A content of the largest size fits. The assertion of DOVECAVE_MESSAGE counts the address too. */
#define CONTENT_MAX DC_API_MESSAGE_MAX
#define CODE_CONFLICT 0x89
#define REPEAT_MS (30 * (int64_t)MSEC_PER_SEC)
#define REPEAT_SHIFT_MAX 5

/* The version of the description. An image has exactly one, so the record is here. */
static const struct dc_desc_version version
	__attribute__((used, section(DC_DESC_SECTION ".version"))) = {
		.head = {.magic = {'D', 'C', 'A', '1'},
			 .size = sizeof(struct dc_desc_version),
			 .kind = DC_DESC_KIND_VERSION},
		.main_version = CONFIG_DOVECAVE_API_VERSION,
};

/* --- Functions, Courier thread --------------------------------------------------------------- */

bool dc_api_input(const struct dc_api_entry *entry, const struct courier_request *request,
		  void *values)
{
	if ((request->content_format != COURIER_FORMAT_CBOR &&
	     request->content_format != COURIER_FORMAT_NONE) ||
	    !dc_api_decode(entry, request->payload, request->payload_len, values)) {
		LOG_WRN("%s: the content does not match the description", entry->address);
		return false;
	}
	return true;
}

uint8_t dc_api_result(const struct dc_api_entry *entry, int result)
{
	LOG_INF("%s: %d", entry->address, result);
	switch (result) {
	case 0:
		return COURIER_CODE_CHANGED;
	case -EINVAL:
		return COURIER_CODE_BAD_REQUEST;
	case -EBUSY:
	case -EAGAIN:
		return CODE_CONFLICT;
	default:
		return COURIER_CODE_INTERNAL_ERROR;
	}
}

uint8_t dc_api_output(const struct dc_api_entry *entry, int result, const void *values,
		      struct courier_response *response)
{
	int n;

	if (result != 0) {
		return dc_api_result(entry, result);
	}
	n = dc_api_encode(entry, values, response->payload, response->payload_cap);
	if (n < 0) {
		/* The function gave a value that the description does not permit. */
		LOG_ERR("%s: wrong value, field %d", entry->address, -n);
		return COURIER_CODE_INTERNAL_ERROR;
	}
	response->payload_len = (size_t)n;
	response->content_format = COURIER_FORMAT_CBOR;
	return COURIER_CODE_CONTENT;
}

/* --- Messages --------------------------------------------------------------------------------- */

enum state {
	FREE,
	/* In the queue of Courier. */
	QUEUED,
	/* The server did not take it. The thread of the SDK sends it again. */
	WAITING,
};

static struct message {
	enum state state;
	/* Queued before the server confirmed the hello of this start: it can still know the earlier
	 * firmware and check the message against the wrong description.
	 */
	bool early;
	/* Answers "not stored" in a row. */
	uint8_t again;
	const struct dc_api_entry *entry;
	int64_t at;
	size_t len;
	uint8_t content[CONTENT_MAX];
} messages[CONFIG_DOVECAVE_API_MESSAGES_MAX];
/* Protects the messages. Not held during a call of the client: the client waits for the Courier
 * thread, and the results of that thread need the lock.
 */
static K_MUTEX_DEFINE(lock);

static void set_state(struct message *m, enum state state, int64_t at)
{
	k_mutex_lock(&lock, K_FOREVER);
	m->state = state;
	m->at = at;
	k_mutex_unlock(&lock);
}

static void on_result(const struct courier_result *result, void *user_data)
{
	struct message *m = user_data;
	int64_t again = 0;

	switch (client_answer(result, &again)) {
	case ANSWER_REPEAT:
		LOG_WRN("%s: not stored by the server, again later", m->entry->address);
		/* 30 s, 1, 2, 4, 8, then each 16 minutes: the cause can be a missing description. */
		again = MAX(again, k_uptime_get() + (REPEAT_MS << m->again));
		m->again = MIN(m->again + 1, REPEAT_SHIFT_MAX);
		set_state(m, WAITING, again);
		break;
	case ANSWER_REFUSED:
		if (m->early) {
			LOG_WRN("%s: the server does not know this firmware yet, again later",
				m->entry->address);
			set_state(m, WAITING, k_uptime_get());
			break;
		}
		LOG_WRN("%s: refused by the server, answer %u.%02u", m->entry->address,
			result->code >> 5, result->code & 0x1f);
		set_state(m, FREE, 0);
		break;
	case ANSWER_STORED:
		LOG_INF("%s: the server has the message", m->entry->address);
		set_state(m, FREE, 0);
		break;
	}
}

static int queue(struct message *m)
{
	return courier_client_send_message(&(struct courier_message){
		.path = m->entry->address,
		.format = COURIER_FORMAT_CBOR,
		.payload = m->content,
		.payload_len = m->len,
		.result = on_result,
		.user_data = m,
	});
}

int dc_api_send(const struct dc_api_entry *entry, const void *values)
{
	struct message *m = NULL;
	int n = 0, r = client_introduce();
	const bool early = !client_accepted();

	if (r != 0) {
		return r;
	}
	k_mutex_lock(&lock, K_FOREVER);
	for (size_t i = 0; i < ARRAY_SIZE(messages) && m == NULL; i++) {
		m = messages[i].state == FREE ? &messages[i] : NULL;
	}
	if (m != NULL) {
		n = dc_api_encode(entry, values, m->content, sizeof(m->content));
	}
	if (m != NULL && n >= 0) {
		m->entry = entry;
		m->early = early;
		m->again = 0;
		m->len = (size_t)n;
		/* Before the call: the answer can come before the call returns. */
		m->state = QUEUED;
	}
	k_mutex_unlock(&lock);
	if (m == NULL) {
		return -ENOSPC;
	}
	if (n < 0) {
		LOG_ERR("%s: wrong value, field %d", entry->address, -n);
		return -EINVAL;
	}
	r = queue(m);
	if (r != 0) {
		set_state(m, FREE, 0);
		return r;
	}
	client_message_queued();
	return 0;
}

void api_repeat(void)
{
	int64_t now = k_uptime_get();

	for (size_t i = 0; i < ARRAY_SIZE(messages); i++) {
		struct message *m = &messages[i];
		bool due;
		int r;

		k_mutex_lock(&lock, K_FOREVER);
		due = m->state == WAITING && now >= m->at;
		if (due) {
			m->state = QUEUED;
			m->early = false;
		}
		k_mutex_unlock(&lock);
		if (!due) {
			continue;
		}
		r = queue(m);
		if (r != 0) {
			LOG_WRN("%s: waits (%d)", m->entry->address, r);
			set_state(m, WAITING, now + 30 * MSEC_PER_SEC);
		} else {
			client_message_queued();
		}
	}
}
