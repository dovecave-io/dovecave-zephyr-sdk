/*
 * Dovecave client: follows the Dovecave device contract, version 1 (docs/messages.md).
 *
 *   POST dc/hello   first message after every start: identifiers, version, boot counter
 *   POST dc/t       measurements, up to 8 in one message
 *   POST dc/s       events: configuration applied, measurements dropped
 *   POST dc/cfg     from the server: configuration, by default {"interval_s": 15..86400}
 *   POST dc/cmd     from the server: identify, reboot, report
 *
 * api.c has the functions and messages of the product.
 *
 * The thread of the SDK measures and sends. The handlers and the results run in the Courier thread.
 * They change the state under a lock and wake the thread of the SDK. No thread holds the lock while
 * it calls the client: the client waits for the Courier thread.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/reboot.h>

#include <courier/client.h>
#include <dovecave/dovecave.h>
#ifdef CONFIG_DOVECAVE_FW_UPDATE
#include <dovecave/update.h>
#endif

#include "contract.h"
#include "internal.h"
#include "store.h"

LOG_MODULE_REGISTER(dovecave, CONFIG_DOVECAVE_LOG_LEVEL);

BUILD_ASSERT(sizeof(CONFIG_DOVECAVE_VERSION) > 1 && sizeof(CONFIG_DOVECAVE_VERSION) <= DC_VERSION_MAX + 1,
	     "Add a file VERSION to the application, or set CONFIG_DOVECAVE_VERSION to 1 to 40 "
	     "characters");
BUILD_ASSERT(sizeof(((struct dovecave_ids *)0)->enrolment_id) == DC_ID_LEN);
BUILD_ASSERT(CONFIG_DOVECAVE_VALUES_MAX <= DC_VALUES_MAX);

/* Measurements that wait for a confirmation. The oldest one goes first if the buffer is full. */
#define RECORDS_MAX      CONFIG_DOVECAVE_RECORDS_MAX
#define RECORDS_PER_SEND 8
/* Below the largest message of the stack, with space for the path. */
#define MESSAGE_MAX      460

/*
 * The age of a measurement is correct when the message enters the queue. The lifetime limits the
 * error: after it the SDK sends the measurement again with its new age.
 */
#define LIFETIME_DATA_S  300
#define LIFETIME_HELLO_S 3600

/* Waiting times after an answer that is no success. */
#define RETRY_MS         (30 * MSEC_PER_SEC)
/* 4.29. The client interface does not pass the option Max-Age. */
#define SLOW_DOWN_MS     (300 * MSEC_PER_SEC)
/* 4.03: the contract allows one hello per day. */
#define NOT_ACTIVE_MS    (24 * 3600 * (int64_t)MSEC_PER_SEC)
/* Between the answer to the command and the restart. */
#define REBOOT_DELAY_S   5

#define CODE(class, detail) ((class) << 5 | (detail))

struct record {
	uint32_t seq;
	int64_t at;
	size_t count;
	struct dovecave_value values[CONFIG_DOVECAVE_VALUES_MAX];
};

struct event {
	bool used;
	uint32_t seq;
	uint32_t code;
	uint8_t detail[9];
	size_t detail_len;
};

static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(wake, 0, 1);

/* All protected by the lock. */
static struct {
	struct dovecave_ids ids;
	bool has_ids;
	struct dc_settings settings;
	uint32_t boot;
	uint32_t seq;
	uint8_t hello_code;

	/* Dovecave accepted the hello of this start. */
	bool accepted;
	/* Dovecave answered 4.03 and did not accept the device since then. */
	bool not_active;
	bool hello_due, hello_busy;
	/* The queue of Courier has or had a hello of this start. */
	bool hello_sent;
	int64_t hello_at;

	struct record records[RECORDS_MAX];
	size_t first, count;
	uint32_t dropped;
	bool data_busy;
	/* Highest number in the message that waits for its answer. */
	uint32_t data_last;
	/* Least time between two messages with measurements. */
	int64_t gap_ms, data_at;
	/* Time of the last message with measurements. */
	int64_t data_sent_at;

	bool config_applied;
	struct event event;
	bool event_busy;
	int64_t event_at;

	/* For the check of a measurement. */
	uint8_t scratch[MESSAGE_MAX];
} app;

static struct dovecave_config config;
static atomic_t running;
static uint32_t reset_reason;
static uint8_t image_digest[DC_DIGEST_LEN];

static void request_hello_locked(void)
{
	app.hello_due = true;
	app.hello_at = 0;
}

/* --- Answers of the server, Courier thread --------------------------------------------------- */

static void not_active_locked(void)
{
	app.accepted = false;
	app.not_active = true;
	app.hello_due = true;
	app.hello_at = k_uptime_get() + NOT_ACTIVE_MS;
	LOG_WRN("Dovecave does not accept this device. Check the identifiers and the state of the "
		"device in the dashboard. Then: dovecave hello");
}

static int64_t retry_at(const struct courier_result *result)
{
	return k_uptime_get() + (result->code == CODE(4, 29) ? SLOW_DOWN_MS : RETRY_MS);
}

/* True if the server refuses the content. The same message would get the same answer. */
static bool refused(const struct courier_result *result)
{
	return result->code == CODE(4, 0) || result->code == CODE(4, 4);
}

#ifdef CONFIG_DOVECAVE_API
enum answer client_answer(const struct courier_result *result, int64_t *again)
{
	if (courier_result_ok(result)) {
		return ANSWER_STORED;
	}
	if (refused(result)) {
		return ANSWER_REFUSED;
	}
	*again = retry_at(result);
	if (result->code == CODE(4, 3)) {
		k_mutex_lock(&lock, K_FOREVER);
		not_active_locked();
		k_mutex_unlock(&lock);
	}
	return ANSWER_REPEAT;
}
#endif

static void on_hello(const struct courier_result *result, void *user_data)
{
	struct dc_hello_answer answer;

	ARG_UNUSED(user_data);
	k_mutex_lock(&lock, K_FOREVER);
	app.hello_busy = false;
	app.hello_code = result->code;
	if (courier_result_ok(result)) {
		app.accepted = true;
		app.not_active = false;
		if (dc_decode_hello_answer(result->payload, result->payload_len, &answer) &&
		    answer.has_interval) {
			app.gap_ms = (int64_t)answer.interval_s * MSEC_PER_SEC;
		}
		LOG_INF("Dovecave accepted the device, at least %u s between messages",
			(uint32_t)(app.gap_ms / MSEC_PER_SEC));
	} else if (result->code == CODE(4, 3)) {
		not_active_locked();
	} else {
		app.hello_due = true;
		app.hello_at = refused(result) ? k_uptime_get() + NOT_ACTIVE_MS : retry_at(result);
		LOG_WRN("hello: status %d, answer %u.%02u", result->status, result->code >> 5,
			result->code & 0x1f);
	}
	k_mutex_unlock(&lock);
	k_sem_give(&wake);
}

static void on_data(const struct courier_result *result, void *user_data)
{
	ARG_UNUSED(user_data);
	k_mutex_lock(&lock, K_FOREVER);
	app.data_busy = false;
	if (courier_result_ok(result) || refused(result)) {
		while (app.count > 0 && app.records[app.first].seq <= app.data_last) {
			app.first = (app.first + 1) % RECORDS_MAX;
			app.count--;
		}
	} else if (result->code == CODE(4, 3)) {
		not_active_locked();
	} else {
		app.data_at = MAX(app.data_at, retry_at(result));
	}
	k_mutex_unlock(&lock);
	if (courier_result_ok(result)) {
		LOG_INF("measurements stored");
	} else {
		LOG_WRN("measurements: status %d, answer %u.%02u", result->status, result->code >> 5,
			result->code & 0x1f);
	}
	k_sem_give(&wake);
}

static void on_event(const struct courier_result *result, void *user_data)
{
	ARG_UNUSED(user_data);
	k_mutex_lock(&lock, K_FOREVER);
	app.event_busy = false;
	if (courier_result_ok(result) || refused(result)) {
		app.event.used = false;
	} else if (result->code == CODE(4, 3)) {
		not_active_locked();
	} else {
		app.event_at = retry_at(result);
	}
	k_mutex_unlock(&lock);
	k_sem_give(&wake);
}

/* --- Requests of the server, Courier thread ---------------------------------------------------- */

static void reboot_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	sys_reboot(SYS_REBOOT_COLD);
}
static K_WORK_DELAYABLE_DEFINE(reboot, reboot_fn);

static uint8_t on_command(const struct courier_request *request, struct courier_response *response,
			  void *user_data)
{
	struct dc_command c;

	ARG_UNUSED(response);
	ARG_UNUSED(user_data);
	if (!dc_decode_command(request->payload, request->payload_len, &c)) {
		return COURIER_CODE_BAD_REQUEST;
	}
	switch (c.command) {
	case DC_IDENTIFY:
		LOG_INF("command: identify, %u s", c.seconds);
		if (config.identify != NULL) {
			config.identify(c.seconds, config.user_data);
		} else if (IS_ENABLED(CONFIG_DOVECAVE_IDENTIFY_LED)) {
			identify_led(c.seconds);
		}
		break;
	case DC_REBOOT:
		LOG_INF("command: reboot in %u s", REBOOT_DELAY_S);
		(void)k_work_reschedule(&reboot, K_SECONDS(REBOOT_DELAY_S));
		break;
	case DC_REPORT:
		LOG_INF("command: report");
		dovecave_hello();
		break;
	}
	return COURIER_CODE_CHANGED;
}
COURIER_RESOURCE_DEFINE(res_command, DC_PATH_COMMAND, COURIER_CODE_POST, COURIER_FRESH_ACTION_S,
			on_command, NULL);

/* Returns 0 or the reason for the refusal. */
static int32_t apply(const struct dc_config *offer, uint32_t *interval_s)
{
	int32_t reason;

	if (config.configure == NULL) {
		return dc_product_config(offer->content, offer->content_len, interval_s);
	}
	reason = config.configure(offer->content, offer->content_len, interval_s,
				  config.user_data);
	if (reason == 0 &&
	    (*interval_s < DC_INTERVAL_MIN_S || *interval_s > DC_INTERVAL_MAX_S)) {
		LOG_ERR("configure: %u is no interval", *interval_s);
		reason = DC_REASON_VALUE;
	}
	return reason;
}

static uint8_t on_config(const struct courier_request *request, struct courier_response *response,
			 void *user_data)
{
	struct dc_config offer;
	struct dc_settings next;
	int32_t reason = 0;
	uint8_t answer[24];
	uint64_t version;
	int n;

	ARG_UNUSED(user_data);
	if (!dc_decode_config(request->payload, request->payload_len, &offer)) {
		return COURIER_CODE_BAD_REQUEST;
	}
	k_mutex_lock(&lock, K_FOREVER);
	if (offer.version > app.settings.config_version) {
		next = app.settings;
		next.config_version = offer.version;
		reason = apply(&offer, &next.interval_s);
		/* Stored before the server gets the confirmation. */
		if (reason == 0 && store_settings_save(&next) != 0) {
			reason = DC_REASON_STORAGE;
		}
		if (reason == 0) {
			app.settings = next;
			app.config_applied = true;
		}
	}
	version = app.settings.config_version;
	k_mutex_unlock(&lock);
	if (reason == 0) {
		LOG_INF("configuration %llu in use", (unsigned long long)version);
	} else {
		LOG_WRN("configuration %llu rejected: %d", (unsigned long long)offer.version, reason);
	}
	k_sem_give(&wake);
	n = dc_encode_config_answer(answer, sizeof(answer), version, reason);
	if (n < 0 || courier_respond(response, COURIER_FORMAT_CBOR, answer, (size_t)n) != 0) {
		return COURIER_CODE_INTERNAL_ERROR;
	}
	return COURIER_CODE_CHANGED;
}
COURIER_RESOURCE_DEFINE(res_config, DC_PATH_CONFIG, COURIER_CODE_POST, COURIER_FRESH_STATE_S,
			on_config, NULL);

/* --- Sending, thread of the SDK ---------------------------------------------------------------------- */

static int send(const char *path, const uint8_t *payload, int len, uint32_t lifetime_s,
		courier_result_cb result)
{
	if (len < 0) {
		LOG_ERR("%s: the message does not follow the contract", path);
		return -EINVAL;
	}
	return courier_client_send_message(&(struct courier_message){
		.path = path,
		.format = COURIER_FORMAT_CBOR,
		.payload = payload,
		.payload_len = (size_t)len,
		.lifetime_s = lifetime_s,
		.result = result,
	});
}

static void send_hello(void)
{
	uint8_t buf[128];
	struct dc_hello h;
	int64_t now = k_uptime_get();
	int len, r;

	k_mutex_lock(&lock, K_FOREVER);
	if (!app.has_ids || !app.hello_due || app.hello_busy || now < app.hello_at) {
		k_mutex_unlock(&lock);
		return;
	}
	h = (struct dc_hello){
		.fw_version = CONFIG_DOVECAVE_VERSION,
		.fw_sequence = CONFIG_DOVECAVE_FW_SEQUENCE,
		.boot = app.boot,
		.reset = reset_reason,
		.config_version = app.settings.config_version,
		.has_uptime = true,
		.uptime_s = (uint32_t)(now / MSEC_PER_SEC),
	};
	memcpy(h.enrolment_id, app.ids.enrolment_id, DC_ID_LEN);
	memcpy(h.class_id, app.ids.class_id, DC_ID_LEN);
	memcpy(h.fw_digest, image_digest, DC_DIGEST_LEN);
	/* Before the call: the answer can come before the call returns. */
	app.hello_due = false;
	app.hello_busy = true;
	k_mutex_unlock(&lock);

	len = dc_encode_hello(buf, sizeof(buf), &h);
	r = send(DC_PATH_HELLO, buf, len, LIFETIME_HELLO_S, on_hello);
	if (r == 0) {
		LOG_INF("hello queued, boot %u", h.boot);
		k_mutex_lock(&lock, K_FOREVER);
		app.hello_sent = true;
		k_mutex_unlock(&lock);
		return;
	}
	if (r != -ENOTCONN) {
		LOG_WRN("hello waits (%d)", r);
	}
	k_mutex_lock(&lock, K_FOREVER);
	app.hello_busy = false;
	app.hello_due = true;
	/* Without a server the device looks again soon: somebody is provisioning it. */
	app.hello_at = now + (r == -ENOTCONN ? 2 * MSEC_PER_SEC : RETRY_MS);
	k_mutex_unlock(&lock);
}

/* Creates the next event. It keeps its number until the server has it. */
static void next_event_locked(void)
{
	struct event e = {.used = true};
	uint64_t detail;

	if (app.event.used) {
		return;
	}
	if (app.config_applied) {
		app.config_applied = false;
		e.code = DC_STATE_CONFIG_APPLIED;
		detail = app.settings.config_version;
	} else if (app.dropped > 0) {
		e.code = DC_STATE_RECORDS_DROPPED;
		detail = app.dropped;
		app.dropped = 0;
	} else {
		return;
	}
	e.seq = ++app.seq;
	e.detail_len = (size_t)dc_encode_uint(e.detail, sizeof(e.detail), detail);
	app.event = e;
}

static void send_event(void)
{
	uint8_t buf[64];
	int64_t now = k_uptime_get();
	struct event e;
	uint32_t boot;
	int len, r;

	k_mutex_lock(&lock, K_FOREVER);
	next_event_locked();
	if (!app.accepted || !app.event.used || app.event_busy || now < app.event_at) {
		k_mutex_unlock(&lock);
		return;
	}
	e = app.event;
	boot = app.boot;
	app.event_busy = true;
	k_mutex_unlock(&lock);

	len = dc_encode_state(buf, sizeof(buf), boot, e.seq, e.code, e.detail, e.detail_len);
	r = send(DC_PATH_STATE, buf, len, LIFETIME_DATA_S, on_event);
	if (r != 0) {
		k_mutex_lock(&lock, K_FOREVER);
		app.event_busy = false;
		app.event_at = now + RETRY_MS;
		k_mutex_unlock(&lock);
	}
}

static void send_data(void)
{
	static uint8_t buf[MESSAGE_MAX];
	struct dc_record out[RECORDS_PER_SEND];
	int64_t now = k_uptime_get();
	size_t n;
	int len = -1, r;

	k_mutex_lock(&lock, K_FOREVER);
	if (!app.accepted || app.count == 0 || app.data_busy || now < app.data_at) {
		k_mutex_unlock(&lock);
		return;
	}
	n = MIN(app.count, RECORDS_PER_SEND);
	for (size_t i = 0; i < n; i++) {
		const struct record *rec = &app.records[(app.first + i) % RECORDS_MAX];

		out[i] = (struct dc_record){
			.seq = rec->seq,
			.age_s = (uint32_t)((now - rec->at) / MSEC_PER_SEC),
			.values = rec->values,
			.count = rec->count,
		};
	}
	/* Fewer measurements if the message is too large. */
	while (n > 0 && len < 0) {
		len = dc_encode_telemetry(buf, sizeof(buf), app.boot, out, n);
		n -= len < 0 ? 1 : 0;
	}
	if (len > 0) {
		app.data_last = out[n - 1].seq;
	}
	app.data_busy = true;
	app.data_at = now + app.gap_ms;
	app.data_sent_at = now;
	k_mutex_unlock(&lock);

	r = send(DC_PATH_TELEMETRY, buf, len, LIFETIME_DATA_S, on_data);
	if (r == 0) {
		LOG_INF("%u measurements queued", (unsigned int)n);
		return;
	}
	LOG_WRN("measurements wait (%d)", r);
	k_mutex_lock(&lock, K_FOREVER);
	app.data_busy = false;
	app.data_at = now + RETRY_MS;
	k_mutex_unlock(&lock);
}

#ifdef CONFIG_DOVECAVE_API
int client_introduce(void)
{
	int r = 0;

	if (atomic_get(&running) == 0 || courier_client_state() == COURIER_CLIENT_STOPPED) {
		return -EAGAIN;
	}
	if (courier_client_state() == COURIER_CLIENT_UNPROVISIONED) {
		return -ENOTCONN;
	}
	/* The hello is the first message after each start. */
	k_mutex_lock(&lock, K_FOREVER);
	r = app.hello_sent ? 0 : -EAGAIN;
	k_mutex_unlock(&lock);
	if (r != 0) {
		send_hello();
	}
	k_mutex_lock(&lock, K_FOREVER);
	r = !app.hello_sent ? -EAGAIN : app.not_active ? -EACCES : 0;
	k_mutex_unlock(&lock);
	return r;
}

bool client_accepted(void)
{
	bool accepted;

	k_mutex_lock(&lock, K_FOREVER);
	accepted = app.accepted;
	k_mutex_unlock(&lock);
	return accepted;
}

/* Measurements that wait go out together, so a later message with them loses nothing. They wait for
 * at most five of these times: many messages of the product must not stop them.
 */
void client_message_queued(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	app.data_at = MIN(MAX(app.data_at, k_uptime_get()) + app.gap_ms,
			  MAX(app.data_at, app.data_sent_at + 5 * app.gap_ms));
	k_mutex_unlock(&lock);
}
#endif

/* --- Measurements ------------------------------------------------------------------------------ */

/* Order of the contract: shorter names first, names of one length by their bytes. */
static bool before(const struct dovecave_value *a, const struct dovecave_value *b)
{
	size_t n = strlen(a->channel), m = strlen(b->channel);

	return n != m ? n < m : strcmp(a->channel, b->channel) < 0;
}

int dovecave_record(const struct dovecave_value *values, size_t count)
{
	struct dovecave_value sorted[CONFIG_DOVECAVE_VALUES_MAX];
	struct dc_record check = {.seq = UINT32_MAX, .age_s = UINT32_MAX, .values = sorted};
	struct record *rec;
	size_t n = 0;
	int len;

	if (values == NULL || count == 0 || count > ARRAY_SIZE(sorted)) {
		return -EINVAL;
	}
	if (atomic_get(&running) == 0) {
		return -EAGAIN;
	}
	for (; n < count; n++) {
		size_t at = n;

		if (values[n].channel == NULL) {
			return -EINVAL;
		}
		for (; at > 0 && before(&values[n], &sorted[at - 1]); at--) {
			sorted[at] = sorted[at - 1];
		}
		sorted[at] = values[n];
	}
	check.count = count;

	k_mutex_lock(&lock, K_FOREVER);
	/* A measurement that breaks the contract would keep all later ones from the server. */
	len = dc_encode_telemetry(app.scratch, sizeof(app.scratch), UINT32_MAX, &check, 1);
	if (len < 0) {
		k_mutex_unlock(&lock);
		return -EINVAL;
	}
	if (app.count == RECORDS_MAX) {
		app.first = (app.first + 1) % RECORDS_MAX;
		app.count--;
		app.dropped++;
	}
	rec = &app.records[(app.first + app.count) % RECORDS_MAX];
	rec->seq = ++app.seq;
	rec->at = k_uptime_get();
	rec->count = count;
	memcpy(rec->values, sorted, count * sizeof(sorted[0]));
	app.count++;
	k_mutex_unlock(&lock);
	k_sem_give(&wake);
	return 0;
}

static void measure(void)
{
	struct dovecave_value values[CONFIG_DOVECAVE_VALUES_MAX];
	size_t n;
	int r;

	if (config.measure == NULL) {
		return;
	}
	memset(values, 0, sizeof(values));
	n = config.measure(values, ARRAY_SIZE(values), config.user_data);
	r = n == 0 ? 0 : dovecave_record(values, n);
	if (r != 0) {
		LOG_ERR("the measurement does not follow the contract (%d)", r);
	}
}

/* --- Application ------------------------------------------------------------------------------- */

void dovecave_status_get(struct dovecave_status *out)
{
	k_mutex_lock(&lock, K_FOREVER);
	*out = (struct dovecave_status){
		.has_ids = app.has_ids,
		.accepted = app.accepted,
		.boot = app.boot,
		.config_version = app.settings.config_version,
		.interval_s = app.settings.interval_s,
		.records = app.count,
		.hello_code = app.hello_code,
	};
	k_mutex_unlock(&lock);
}

int dovecave_ids_set(const struct dovecave_ids *ids)
{
	int r;

	if (atomic_get(&running) == 0) {
		return -EAGAIN;
	}
	k_mutex_lock(&lock, K_FOREVER);
	r = store_ids_save(ids);
	if (r == 0) {
		app.ids = *ids;
		app.has_ids = true;
		request_hello_locked();
	}
	k_mutex_unlock(&lock);
	k_sem_give(&wake);
	return r;
}

void dovecave_hello(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	request_hello_locked();
	k_mutex_unlock(&lock);
	k_sem_give(&wake);
}

#ifdef CONFIG_DOVECAVE_FW_UPDATE
/* Before the limit of update.c, which resets the device too. */
#define SELF_TEST_S (CONFIG_DOVECAVE_FW_TRIAL_TIMEOUT_S - 10)

/*
 * First boot of a new image. The image stays if Dovecave answered its hello: storage, Bluetooth,
 * keys and the way to the next update work then. Runs in the thread of the SDK.
 */
static bool self_test(void *user_data)
{
	int64_t end = k_uptime_get() + (int64_t)SELF_TEST_S * MSEC_PER_SEC;
	bool ok = false;

	ARG_UNUSED(user_data);
	LOG_INF("trial of image %d: waits for Dovecave", CONFIG_DOVECAVE_FW_SEQUENCE);
	while (!ok && k_uptime_get() < end) {
		send_hello();
		(void)k_sem_take(&wake, K_SECONDS(1));
		k_mutex_lock(&lock, K_FOREVER);
		ok = app.accepted;
		k_mutex_unlock(&lock);
	}
	if (ok && config.self_test != NULL) {
		ok = config.self_test(config.user_data);
	}
	if (ok) {
		/* The contract asks for a hello after the confirmation. */
		dovecave_hello();
	}
	return ok;
}
#endif

/*
 * A device that reports less often than T_401 has no response in this time also in normal operation,
 * and a forged error could then start a handshake. So T_401 is two intervals, at least the value of
 * the configuration and at most 24 h.
 */
static void set_recovery(uint32_t interval_s)
{
	uint32_t hours = DIV_ROUND_UP(2U * interval_s, 3600U);
	int r;

	hours = CLAMP(hours, CONFIG_COURIER_RECOVERY_AFTER_401_HOURS, 24U);
	r = courier_recovery_after_401_set((uint8_t)hours);
	if (r != 0) {
		LOG_ERR("courier_recovery_after_401_set: %d", r);
	}
}

static void thread_fn(void *p1, void *p2, void *p3)
{
	int64_t measure_at = 0;
	uint32_t recovery_for_s = 0;
	int r = device_image_digest(image_digest);

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	if (r != 0) {
		LOG_WRN("digest of the image: %d", r);
	}
#ifdef CONFIG_DOVECAVE_FW_UPDATE
	dovecave_update_self_test_set(self_test, NULL);
#endif
	r = courier_client_start(NULL);
	if (r != 0) {
		LOG_ERR("courier_client_start: %d", r);
		return;
	}
	for (;;) {
		uint32_t interval_s;

		k_mutex_lock(&lock, K_FOREVER);
		interval_s = app.settings.interval_s;
		k_mutex_unlock(&lock);
		if (interval_s != recovery_for_s) {
			recovery_for_s = interval_s;
			set_recovery(interval_s);
		}
		/* A shorter interval of a new configuration counts at once. */
		measure_at = MIN(measure_at, k_uptime_get() + (int64_t)interval_s * MSEC_PER_SEC);
		if (k_uptime_get() >= measure_at) {
			measure_at = k_uptime_get() + (int64_t)interval_s * MSEC_PER_SEC;
			measure();
		}
		send_hello();
		send_event();
		send_data();
#ifdef CONFIG_DOVECAVE_API
		if (client_accepted()) {
			api_repeat();
		}
#endif
		(void)k_sem_take(&wake, K_SECONDS(1));
	}
}

static K_THREAD_STACK_DEFINE(thread_stack, CONFIG_DOVECAVE_THREAD_STACK_SIZE);
static struct k_thread thread;

int dovecave_start(const struct dovecave_config *c)
{
	static bool called;
	int r;

	k_mutex_lock(&lock, K_FOREVER);
	if (called) {
		k_mutex_unlock(&lock);
		return -EALREADY;
	}
	called = true;
	if (c != NULL) {
		config = *c;
	}
	if (IS_ENABLED(CONFIG_DOVECAVE_IDENTIFY_LED) && config.identify == NULL) {
		identify_led_init();
	}
	reset_reason = device_reset_reason();
	app.gap_ms = DC_INTERVAL_DEFAULT_S * MSEC_PER_SEC;
	r = store_init();
	if (r == 0) {
		/* Before the first hello. The counter never has the same value twice. */
		r = store_next_boot(&app.boot);
	}
	if (r == 0) {
		r = store_settings_load(&app.settings);
	}
	if (r == 0) {
		r = store_ids_load(&app.ids);
		app.has_ids = r == 0;
		r = r == -ENOENT ? 0 : r;
	}
	request_hello_locked();
	k_mutex_unlock(&lock);
	if (r != 0) {
		LOG_ERR("storage of the SDK: %d", r);
		return r;
	}
	if (!app.has_ids) {
		LOG_WRN("no identifiers. In the shell: dovecave set <enrolment_id> <class_id>");
	}
	atomic_set(&running, 1);
	k_thread_create(&thread, thread_stack, K_THREAD_STACK_SIZEOF(thread_stack), thread_fn, NULL,
			NULL, NULL, CONFIG_DOVECAVE_THREAD_PRIORITY, 0, K_NO_WAIT);
	k_thread_name_set(&thread, "dovecave");
	return 0;
}
