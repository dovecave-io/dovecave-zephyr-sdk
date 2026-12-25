/*
 * Dovecave diagnostics: stores the report of a crash after the start and sends it, one message at a
 * time. docs/diagnostics.md, Sections 8 and 9.
 *
 * All steps run in a work queue of the diagnostics or in a call of the application, one at a time
 * under `lock`. Both wait for the Courier thread. The Courier thread therefore never takes the
 * lock: its callbacks leave an atomic value and start the work.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/byteorder.h>

#include <courier/extension.h>
#include <dovecave/diagnostics.h>

#include "diagnostics.h"

LOG_MODULE_REGISTER(dovecave_diag, CONFIG_DOVECAVE_LOG_LEVEL);

/* Records of courier_data_store(). A message has the number of its record: 1 is the crash message,
 * 2 to 9 are the log messages.
 */
#define RECORD(n)     (CONFIG_DOVECAVE_DIAGNOSTICS_DATA_ID + (n))
#define RECORD_STATE  0
#define RECORD_CRASH  1
#define RECORD_LOG    2
#define RECORD_LAST   (RECORD_LOG + DIAG_PARTS_MAX - 1)
/* Build ID of the image that started a trial of another image. */
#define RECORD_TRIAL  (RECORD_LAST + 1)
BUILD_ASSERT(RECORD(RECORD_TRIAL) <= COURIER_DATA_ID_MAX);

#define CREDITS       4
#define CREDIT_TIME   K_HOURS(1)
#define ATTEMPTS      3
#define RETRY_MS      (3600 * MSEC_PER_SEC)
/* The queue of Courier is full, or the storage failed. No attempt. */
#define FULL_MS       (60 * MSEC_PER_SEC)
#define QUEUE_PLACES  COURIER_EXTENSION_QUEUE_PLACES

#define CODE_NOT_NOW      0x9d /* 4.29 */
#define CODE_EMPTY        0x96 /* 4.22 */
#define CODE_BUSY         0xa3 /* 5.03 */

static struct {
	bool enabled;
	uint8_t credits;
	/* Records of the present report that wait for an answer of the server. 0: no report. */
	uint8_t next;
	uint8_t last;
	/* Attempts for `next`. */
	uint8_t attempts;
	uint32_t dropped;
	/* First bytes of the identifier of the last report. */
	uint32_t last_id;
	/* Identifier of the message in the queue of Courier, 0 if there is none. It stays after the
	 * end of the report. As long as it is there, no other report starts. The diagnostics
	 * therefore use one place of the queue at most.
	 */
	uint32_t queued;
} st;

static K_MUTEX_DEFINE(lock);
static bool loaded;
/* The record RECORD_TRIAL has done its work. */
static bool trial_over;
static uint8_t buf[DIAG_PAYLOAD_MAX];

/* Number of the callback. A late answer to an older message has another number. */
static uint32_t flight;
/* Uptime of the next attempt. */
static int64_t not_before;
enum { ANSWER_NONE, ANSWER_STORED, ANSWER_LATER, ANSWER_REFUSED };
static atomic_t answer;

/* For the Courier thread. */
#define SHARED_ENABLED BIT(0)
#define SHARED_WAITING BIT(1)
/* A request of the server may use a credit. */
#define SHARED_CREDIT  BIT(2)
static atomic_t shared;
static atomic_t requested;

static void run_fn(struct k_work *work);
static void credit_fn(struct k_work *work);
static int watch(uint32_t id);
static K_WORK_DELAYABLE_DEFINE(run, run_fn);
static K_WORK_DELAYABLE_DEFINE(credit, credit_fn);
static struct k_work_q queue;
static K_THREAD_STACK_DEFINE(queue_stack, CONFIG_DOVECAVE_DIAGNOSTICS_STACK_SIZE);

static void run_at(k_timeout_t delay)
{
	(void)k_work_reschedule_for_queue(&queue, &run, delay);
}

/* --- State record -------------------------------------------------------------------------- */

#define STATE_LEN     20
#define STATE_VERSION 2

static bool busy(void)
{
	return st.next != 0 || st.queued != 0;
}

static void publish(void)
{
	/* The last credit is for a crash. */
	atomic_set(&shared, (st.enabled ? SHARED_ENABLED : 0) | (busy() ? SHARED_WAITING : 0) |
				    (st.credits > 1 ? SHARED_CREDIT : 0));
}

/* One write. It decides whether a report exists. */
static int save(void)
{
	uint8_t b[STATE_LEN] = {
		STATE_VERSION, st.enabled, st.credits, st.next, st.last, st.attempts,
	};
	uint32_t missed = diag_missed();
	int r;

	sys_put_le32(st.dropped + missed, &b[8]);
	sys_put_le32(st.last_id, &b[12]);
	sys_put_le32(st.queued, &b[16]);
	r = courier_data_store(RECORD(RECORD_STATE), b, sizeof(b));
	if (r == 0) {
		st.dropped += missed;
		diag_missed_set(0);
	} else {
		LOG_ERR("diagnostics: storage %d", r);
	}
	publish();
	return r;
}

static void load(void)
{
	uint8_t b[STATE_LEN];
	int r = courier_data_load(RECORD(RECORD_STATE), b, sizeof(b));

	st.enabled = IS_ENABLED(CONFIG_DOVECAVE_DIAGNOSTICS_ENABLED);
	st.credits = CREDITS;
	if (r != sizeof(b) || b[0] != STATE_VERSION) {
		return;
	}
	st.enabled = b[1] != 0;
	st.credits = MIN(b[2], CREDITS);
	if (b[3] >= RECORD_CRASH && b[3] <= b[4] && b[4] <= RECORD_LAST) {
		st.next = b[3];
		st.last = b[4];
		st.attempts = b[5];
	}
	st.dropped = sys_get_le32(&b[8]);
	st.last_id = sys_get_le32(&b[12]);
	st.queued = sys_get_le32(&b[16]);
	if (st.next != 0 && st.attempts >= ATTEMPTS && st.queued == 0) {
		/* Resets between the sending and the storing of the identifier. The queue has
		 * messages that nobody knows. The report keeps its place for a time.
		 */
		not_before = RETRY_MS;
	}
}

static void remove_messages(void)
{
	/* Removing a record that does not exist writes nothing. */
	for (uint16_t n = RECORD_CRASH; n <= RECORD_LAST; n++) {
		(void)courier_data_remove(RECORD(n));
	}
}

/* The present report is at its end. The state comes first: without it a record has no meaning. */
static int finish(void)
{
	int r;

	st.next = 0;
	st.last = 0;
	st.attempts = 0;
	not_before = 0;
	r = save();
	remove_messages();
	return r;
}

/* --- Making a report ----------------------------------------------------------------------- */

static int store_message(uint16_t n, size_t len)
{
	return len == 0 ? -EMSGSIZE : courier_data_store(RECORD(n), buf, len);
}

/* Returns the number of messages or a negative errno value. */
static int store_log(const uint8_t *id, const struct diag_image *image, enum diag_cause cause)
{
	static char part[DIAG_TEXT_MAX];
	struct diag_log log = {.cause = cause, .text = part};
	struct diag_text text;
	size_t at;
	int r;

	diag_log_text(&text);
	log.parts = diag_text_parts(&text, &at);
	for (; log.part < log.parts; log.part++) {
		log.text_len = diag_text_part(&text, at, part);
		at += log.text_len;
		r = store_message(RECORD_LOG + log.part,
				  diag_encode_log(buf, sizeof(buf), id, image, &log));
		if (r != 0) {
			return r;
		}
	}
	return log.parts;
}

/* The same content as the report, for a developer at the console. */
static void log_report(const struct diag_crash *crash, const struct diag_trace *trace)
{
	static char text[DIAG_TRACE_MAX * sizeof(" 0x00000000")];
	size_t len = 0;

	LOG_INF("diagnostics: report of a %s, reason %u, thread %s",
		crash->kind == DIAG_FAULT      ? "crash"
		: crash->kind == DIAG_WATCHDOG ? "watchdog reset"
					       : "CPU lockup",
		crash->reason, crash->thread[0] == '\0' ? "?" : crash->thread);
	for (size_t i = 0; i < trace->count; i++) {
		len += snprintk(&text[len], sizeof(text) - len, "%s0x%x", i == 0 ? "" : " ",
				trace->address[i]);
	}
	if (len > 0) {
		LOG_INF("diagnostics: addresses %s", text);
	}
	bin2hex(crash->image.build_id, crash->image.build_id_len, text, sizeof(text));
	LOG_INF("diagnostics: build ID %s, version %s", text, crash->image.version);
}

/* Stores the messages, then the state. After a loss of power before the last write the messages
 * have no meaning, and the next start removes them.
 */
static int store_crash(void)
{
	static struct diag_crash crash;
	static struct diag_trace trace;
	uint8_t id[DIAG_REPORT_ID];
	uint8_t credits = st.credits;
	uint32_t dropped = st.dropped;
	uint32_t missed = diag_missed();
	int parts;
	int r = diag_pending_id(id);

	if (r != 0) {
		return r;
	}
	if (diag_pending() == DIAG_FAULT && sys_get_le32(id) == st.last_id) {
		/* A crash came between the last write and the release of the region. */
		return 0;
	}
	diag_pending_get(&crash, &trace);
	parts = store_log(id, &crash.image, DIAG_CAUSE_CRASH);
	if (parts < 0) {
		return parts;
	}
	crash.log_parts = (uint8_t)parts;
	WRITE_BIT(crash.present, DIAG_KEY_LOG_PARTS, parts > 0);
	crash.dropped = dropped + missed;
	WRITE_BIT(crash.present, DIAG_KEY_DROPPED, crash.dropped > 0);
	r = store_message(RECORD_CRASH, diag_encode_crash(buf, sizeof(buf), id, &crash, &trace));
	if (r != 0) {
		return r;
	}
	/* The message has the number. */
	diag_missed_set(0);
	st.dropped = 0;
	st.credits--;
	st.next = RECORD_CRASH;
	st.last = (uint8_t)(RECORD_CRASH + parts);
	st.attempts = 0;
	st.last_id = sys_get_le32(id);
	r = save();
	if (r != 0) {
		st.next = 0;
		st.credits = credits;
		st.dropped = dropped;
		diag_missed_set(missed);
		publish();
		return r;
	}
	log_report(&crash, &trace);
	return 0;
}

/* The record in the region, once per start. */
static void collect(void)
{
	int r = 0;

	if (diag_pending() == DIAG_NONE) {
		return;
	}
	if (st.enabled) {
		if (busy() || st.credits == 0) {
			r = -EBUSY;
		} else {
			r = store_crash();
		}
		if (r != 0) {
			LOG_WRN("diagnostics: a crash without a report (%d)", r);
			diag_missed_set(diag_missed() + 1U);
		}
	}
	diag_pending_release();
}

static int start_log(enum diag_cause cause)
{
	uint8_t id[DIAG_REPORT_ID];
	int parts;
	int r = courier_extension_random(id, sizeof(id));

	if (r != 0) {
		return r;
	}
	if (cause == DIAG_CAUSE_REQUEST && st.credits <= 1) {
		return -EBUSY;
	}
	diag_log_hold(true);
	parts = store_log(id, diag_image_running(), cause);
	diag_log_hold(false);
	if (parts <= 0) {
		return parts == 0 ? -ENODATA : parts;
	}
	st.next = RECORD_LOG;
	st.last = (uint8_t)(RECORD_LOG + parts - 1);
	st.attempts = 0;
	if (cause == DIAG_CAUSE_REQUEST) {
		/* The flash pays for each request. The application limits its own calls. */
		st.credits--;
		(void)k_work_schedule_for_queue(&queue, &credit, CREDIT_TIME);
	}
	r = save();
	if (r != 0) {
		st.next = 0;
		publish();
	}
	return r;
}

/* A watchdog and a lockup leave no record in the region, so the report gets build ID and version of
 * the image that runs. That is wrong after a trial that failed: MCUboot restored this image, and the
 * other one stopped. The record of update.c shows it: this image wrote it, and it runs again.
 */
static void check_trial(void)
{
	const struct diag_image *image = diag_image_running();
	int r = courier_data_load(RECORD(RECORD_TRIAL), buf, sizeof(buf));

	if (r != image->build_id_len || memcmp(buf, image->build_id, r) != 0) {
		/* None, or this is the new image. */
		return;
	}
	if (diag_pending() == DIAG_WATCHDOG || diag_pending() == DIAG_LOCKUP) {
		diag_pending_image_unknown();
	}
	trial_over = true;
}

/* Reads the state and the region, once after the start of Courier. */
static int prepare(void)
{
	/* 0 only in a thread that may wait for the Courier thread. */
	struct courier_status status;
	int r = courier_status_get(&status);

	if (r != 0) {
		return r;
	}
	if (loaded) {
		return 0;
	}
	loaded = true;
	load();
	if (st.queued != 0 && watch(st.queued) != 1) {
		/* Answered or expired, and the reset came before the result was stored. */
		st.queued = 0;
	}
	check_trial();
	diag_record(st.enabled);
	if (!st.enabled) {
		diag_missed_set(0);
		diag_log_clear();
	}
	if (st.next == 0) {
		remove_messages();
	}
	collect();
	if (trial_over) {
		/* After the report has its place. */
		(void)courier_data_remove(RECORD(RECORD_TRIAL));
	}
	publish();
	if (st.credits < CREDITS) {
		(void)k_work_reschedule_for_queue(&queue, &credit, CREDIT_TIME);
	}
	return 0;
}

/* --- Sending ------------------------------------------------------------------------------- */

/* Runs in the Courier thread. */
static void on_result(const struct courier_result *result, void *user_data)
{
	uint8_t class = result->code >> 5;
	uint32_t a = ANSWER_LATER;

	if (courier_result_ok(result)) {
		a = ANSWER_STORED;
	} else if (result->status == 0 && class == 4 && result->code != CODE_NOT_NOW) {
		a = ANSWER_REFUSED;
	}
	atomic_set(&answer, (atomic_val_t)(((uint32_t)(uintptr_t)user_data << 2) | a));
	run_at(K_NO_WAIT);
}

static void *next_flight(void)
{
	flight = (flight + 1U) & (UINT32_MAX >> 2);
	return (void *)(uintptr_t)flight;
}

static int watch(uint32_t id)
{
	return courier_extension_watch(id, on_result, next_flight());
}

static void handle_answer(void)
{
	uint32_t a = (uint32_t)atomic_set(&answer, ANSWER_NONE);

	if ((a & 3U) == ANSWER_NONE || st.queued == 0 || a >> 2 != flight) {
		return;
	}
	st.queued = 0;
	if (st.next == 0) {
		/* The report ended before its message left the queue. */
		(void)save();
	} else if ((a & 3U) == ANSWER_STORED && st.next < st.last) {
		/* Stored together with the next attempt. */
		st.next++;
		st.attempts = 0;
	} else if ((a & 3U) == ANSWER_LATER && st.attempts < ATTEMPTS) {
		not_before = k_uptime_get() + RETRY_MS;
	} else {
		LOG_INF("diagnostics: %s", (a & 3U) == ANSWER_STORED ? "the server has the report"
					   : (a & 3U) == ANSWER_REFUSED
						   ? "the server does not take the report"
						   : "no answer, the report is deleted");
		(void)finish();
	}
}

static void send_next(void)
{
	struct courier_message m = {
		.path = st.next == RECORD_CRASH ? "diag/crash" : "diag/log",
		.format = COURIER_FORMAT_CBOR,
		.payload = buf,
		.result = on_result,
	};
	int64_t now = k_uptime_get();
	int r;

	if (st.next == 0 || st.queued != 0 || courier_client_state() != COURIER_CLIENT_READY) {
		return;
	}
	if (now < not_before) {
		run_at(K_MSEC(not_before - now));
		return;
	}
	if (st.attempts >= ATTEMPTS) {
		LOG_INF("diagnostics: no answer before the restart, the report is deleted");
		(void)finish();
		return;
	}
	r = courier_extension_queued();
	if (r < 0 || r >= QUEUE_PLACES) {
		/* No attempt and no write. */
		run_at(K_MSEC(FULL_MS));
		return;
	}
	r = courier_data_load(RECORD(st.next), buf, sizeof(buf));
	if (r <= 0) {
		LOG_ERR("diagnostics: message %u: %d", st.next, r);
		(void)finish();
		return;
	}
	m.payload_len = (size_t)r;
	/* The number of attempts comes first, the identifier of the message after it. A device that
	 * always resets between both would otherwise fill the queue with copies.
	 */
	st.attempts++;
	r = save();
	if (r == 0) {
		m.user_data = next_flight();
		r = courier_extension_send(&m, &st.queued);
		if (r != 0) {
			st.queued = 0;
			st.attempts--;
		}
		/* The message is in the queue also if this write fails. */
		(void)save();
	} else {
		st.attempts--;
	}
	if (r != 0) {
		not_before = now + FULL_MS;
		run_at(K_MSEC(FULL_MS));
	}
}

static void run_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	k_mutex_lock(&lock, K_FOREVER);
	if (prepare() == 0) {
		handle_answer();
		if (atomic_set(&requested, 0) != 0 && st.enabled && !busy()) {
			(void)start_log(DIAG_CAUSE_REQUEST);
		}
		send_next();
	}
	k_mutex_unlock(&lock);
}

static void credit_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	k_mutex_lock(&lock, K_FOREVER);
	if (st.credits < CREDITS) {
		st.credits++;
		(void)save();
	}
	if (st.credits < CREDITS) {
		(void)k_work_reschedule_for_queue(&queue, &credit, CREDIT_TIME);
	}
	k_mutex_unlock(&lock);
}

/* Runs in the Courier thread, the first time during courier_client_start(). */
static void on_state(enum courier_client_state state, void *user_data)
{
	ARG_UNUSED(state);
	ARG_UNUSED(user_data);
	run_at(K_NO_WAIT);
}
COURIER_STATE_OBSERVER_DEFINE(dovecave_diagnostics_state, on_state, NULL);

#ifdef CONFIG_DOVECAVE_DIAGNOSTICS_LOG_ON_REQUEST
static uint8_t on_log_request(const struct courier_request *request,
			      struct courier_response *response, void *user_data)
{
	struct diag_text text;
	atomic_val_t s = atomic_get(&shared);

	ARG_UNUSED(response);
	ARG_UNUSED(user_data);
	if (request->payload_len != 0) {
		return COURIER_CODE_BAD_REQUEST;
	}
	if ((s & SHARED_ENABLED) == 0) {
		return COURIER_CODE_NOT_FOUND;
	}
	if ((s & SHARED_WAITING) != 0) {
		return CODE_BUSY;
	}
	if ((s & SHARED_CREDIT) == 0) {
		return CODE_NOT_NOW;
	}
	diag_log_text(&text);
	if (text.len == 0) {
		return CODE_EMPTY;
	}
	atomic_set(&requested, 1);
	run_at(K_NO_WAIT);
	return COURIER_CODE_CHANGED;
}
COURIER_RESOURCE_DEFINE(dovecave_diagnostics_log, "diag/log", COURIER_CODE_POST,
			COURIER_FRESH_ACTION_S, on_log_request, NULL);
#endif

/* Runs in the Courier thread. */
void diag_trial_start(void)
{
	const struct diag_image *image = diag_image_running();
	int r = courier_data_store(RECORD(RECORD_TRIAL), image->build_id, image->build_id_len);

	if (r != 0) {
		LOG_WRN("diagnostics: storage %d", r);
	}
}

static int queue_start(void)
{
	const struct k_work_queue_config config = {.name = "dovecave_diag"};

	k_work_queue_start(&queue, queue_stack, K_THREAD_STACK_SIZEOF(queue_stack),
			   K_PRIO_PREEMPT(10), &config);
	return 0;
}
SYS_INIT(queue_start, APPLICATION, 0);

/* --- Application --------------------------------------------------------------------------- */

/* Takes the lock if this thread may wait. A callback of Courier would wait for itself. */
static int enter(void)
{
	struct courier_status status;
	int r = courier_status_get(&status);

	if (r != 0) {
		return r;
	}
	k_mutex_lock(&lock, K_FOREVER);
	r = prepare();
	if (r != 0) {
		k_mutex_unlock(&lock);
	}
	return r;
}

int dovecave_diagnostics_status(struct dovecave_diagnostics_status *out)
{
	int r;

	if (out == NULL) {
		return -EINVAL;
	}
	r = enter();
	if (r != 0) {
		return r;
	}
	out->dropped = st.dropped + diag_missed();
	out->waiting = st.next == 0 ? 0 : st.last - st.next + 1;
	out->credits = st.credits;
	out->enabled = st.enabled;
	k_mutex_unlock(&lock);
	return 0;
}

int dovecave_diagnostics_enable(bool enabled)
{
	int r = enter();

	if (r != 0) {
		return r;
	}
	if (enabled != st.enabled) {
		st.enabled = enabled;
		diag_record(enabled);
		diag_log_clear();
		if (enabled) {
			r = save();
		} else {
			st.dropped = 0;
			diag_missed_set(0);
			r = finish();
		}
	}
	k_mutex_unlock(&lock);
	return r;
}

int dovecave_diagnostics_log_send(void)
{
	int r;

	if (!IS_ENABLED(CONFIG_DOVECAVE_DIAGNOSTICS_LOG)) {
		return -ENOTSUP;
	}
	r = enter();
	if (r != 0) {
		return r;
	}
	if (!st.enabled) {
		r = -EPERM;
	} else if (busy()) {
		r = -EBUSY;
	} else {
#ifdef CONFIG_DOVECAVE_DIAGNOSTICS_LOG
		/* The last lines can still wait for the logging thread. */
		for (int i = 0; i < 20 && log_buffered_cnt() > 0; i++) {
			k_sleep(K_MSEC(10));
		}
#endif
		r = start_log(DIAG_CAUSE_APPLICATION);
		if (r == 0) {
			run_at(K_NO_WAIT);
		}
	}
	k_mutex_unlock(&lock);
	return r;
}
