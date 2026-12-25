/*
 * Shared by the source files of the diagnostics. Not an application interface.
 * docs/diagnostics.md is the description.
 *
 *   diagnostics.c           report, storage, sending
 *   diagnostics_capture.c   crash record in the RAM region
 *   diagnostics_log.c       log recorder in the RAM region
 *   diagnostics_message.c   messages in CBOR
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_DIAGNOSTICS_INTERNAL_H_
#define DOVECAVE_DIAGNOSTICS_INTERNAL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/sys/util.h>

/* Limits of the messages. */
#define DIAG_PAYLOAD_MAX  480
#define DIAG_REPORT_ID    8
#define DIAG_BUILD_ID_MIN 8
#define DIAG_BUILD_ID_MAX 20
#define DIAG_VERSION_MAX  40
#define DIAG_THREAD_MAX   31
#define DIAG_TRACE_MAX    16
#define DIAG_TEXT_MAX     384
#define DIAG_LINE_MAX     160
#define DIAG_PARTS_MAX    8

enum diag_kind { DIAG_NONE, DIAG_FAULT, DIAG_WATCHDOG, DIAG_LOCKUP };
enum diag_cause { DIAG_CAUSE_CRASH = 1, DIAG_CAUSE_APPLICATION, DIAG_CAUSE_REQUEST };

/* Values of key 11. */
#define DIAG_FLAG_INTERRUPT  1U
#define DIAG_FLAG_INCOMPLETE 2U
/* LR had data and no address of the code. The report has 0 in its place. */
#define DIAG_FLAG_NO_LR      4U

/* Keys of the optional fields of a crash message. diag_crash.present has BIT(key). */
enum {
	DIAG_KEY_REASON = 6,
	DIAG_KEY_UPTIME,
	DIAG_KEY_THREAD,
	DIAG_KEY_TRACE,
	DIAG_KEY_REGISTERS,
	DIAG_KEY_FLAGS,
	DIAG_KEY_CODE,
	DIAG_KEY_DROPPED,
	DIAG_KEY_LOG_PARTS,
};

/* The image that crashed. It can differ from the image that sends the report. */
struct diag_image {
	uint8_t build_id_len;
	uint8_t build_id[DIAG_BUILD_ID_MAX];
	char version[DIAG_VERSION_MAX + 1];
};

struct diag_trace {
	uint32_t count;
	uint32_t address[DIAG_TRACE_MAX];
};

struct diag_crash {
	uint32_t present;
	uint32_t reason;
	uint32_t uptime_s;
	uint32_t registers[4];
	uint32_t code;
	uint32_t dropped;
	uint8_t kind;
	uint8_t flags;
	uint8_t log_parts;
	char thread[DIAG_THREAD_MAX + 1];
	struct diag_image image;
};

struct diag_log {
	uint8_t cause;
	uint8_t part;
	uint8_t parts;
	const char *text;
	size_t text_len;
};

/* --- diagnostics_message.c ----------------------------------------------------------------- */

/* Return the length of the message, or 0 if it does not fit. */
size_t diag_encode_crash(uint8_t *out, size_t cap, const uint8_t id[DIAG_REPORT_ID],
			 const struct diag_crash *crash, const struct diag_trace *trace);
size_t diag_encode_log(uint8_t *out, size_t cap, const uint8_t id[DIAG_REPORT_ID],
		       const struct diag_image *image, const struct diag_log *log);

/* Text of the log ring: `len` bytes from `start` on, in a ring of `size` bytes. */
struct diag_text {
	const uint8_t *ring;
	size_t size;
	size_t start;
	size_t len;
};

/* Copies the part of the text that starts at `from`: whole lines, at most DIAG_TEXT_MAX bytes, only
 * printable ASCII. `out` may be NULL. Returns the length, 0 at the end of the text.
 */
size_t diag_text_part(const struct diag_text *text, size_t from, char *out);
/* Number of parts, at most DIAG_PARTS_MAX. `from` gets the start of the first part: the oldest
 * lines are left out if there are more parts.
 */
uint8_t diag_text_parts(const struct diag_text *text, size_t *from);

/* --- diagnostics_capture.c ----------------------------------------------------------------- */

/* The region of RAM that survives a software reset. */
#define DIAG_HEAD 512

struct diag_region {
	union {
		struct {
			uint32_t magic;
			/* Crashes that got no record. Complement for a check. */
			uint32_t missed;
			uint32_t missed_check;
			/* Report identifier of the record. It exists from the first attempt to
			 * store the report on.
			 */
			uint32_t id_valid;
			uint8_t id[DIAG_REPORT_ID];
			/* The record. It counts if both values are right. */
			uint32_t valid;
			uint32_t crc;
			struct diag_crash crash;
			uint32_t trace_crc;
			struct diag_trace trace;
			/* Position and size of the log text, see diagnostics_log.c. */
			uint32_t log_position;
			uint32_t log_size;
		};
		uint8_t head[DIAG_HEAD];
	};
	uint8_t log[];
};

/* NULL if there is no region yet. */
struct diag_region *diag_region_get(void);
/* Writes back the data cache, if the CPU has one. */
void diag_region_sync(void);

/* What this start has to report. */
enum diag_kind diag_pending(void);
/* Crash and trace of the pending report. The trace has no address if there is none. */
void diag_pending_get(struct diag_crash *crash, struct diag_trace *trace);
/* The report of a watchdog or a lockup gets eight zero bytes and "unknown" instead of the build ID and
 * the version of this image.
 */
void diag_pending_image_unknown(void);
/* Identifier of the pending report. The same one after a further reset. */
int diag_pending_id(uint8_t id[DIAG_REPORT_ID]);
/* The report is stored or not wanted. The region takes the next record. */
void diag_pending_release(void);

uint32_t diag_missed(void);
void diag_missed_set(uint32_t n);

/* Off: no record and no log lines. */
void diag_record(bool on);
bool diag_recording(void);

const struct diag_image *diag_image_running(void);

/* --- diagnostics.c ------------------------------------------------------------------------- */

/* This image asked MCUboot for the trial of another image. Runs in the Courier thread. */
void diag_trial_start(void);

/* --- diagnostics_log.c --------------------------------------------------------------------- */

#ifdef CONFIG_DOVECAVE_DIAGNOSTICS_LOG
void diag_log_clear(void);
void diag_log_text(struct diag_text *text);
/* Holds the recorder while somebody reads the text. */
void diag_log_hold(bool hold);
#else
static inline void diag_log_clear(void)
{
}
static inline void diag_log_text(struct diag_text *text)
{
	*text = (struct diag_text){0};
}
static inline void diag_log_hold(bool hold)
{
	ARG_UNUSED(hold);
}
#endif

/* The text stays in one piece on its way through the messages. */
static inline char diag_printable(char c)
{
	return c >= 0x20 && c < 0x7f ? c : '?';
}

/* --- Stack walk (arm_stack_walk.c) ----------------------------------------------------------- */

struct diag_walk_start {
	uint32_t pc;
	uint32_t lr;
	/* Stack pointer before the exception. */
	uint32_t sp;
	uint32_t r4_r11[8];
	/* pc is a return address and not the instruction that failed. */
	bool is_return;
};

/* Returns false to end the walk. */
typedef bool (*diag_walk_cb)(void *cookie, uint32_t address);

void diag_stack_walk(const struct diag_walk_start *from, diag_walk_cb cb, void *cookie);

#endif /* DOVECAVE_DIAGNOSTICS_INTERNAL_H_ */
