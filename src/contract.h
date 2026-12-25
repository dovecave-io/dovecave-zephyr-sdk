/*
 * Messages of the Dovecave device contract, version 1: CBOR encoder and decoder.
 *
 * Plain C without Zephyr. tests/contract/contract_test.py checks it against the test vectors of the
 * contract.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef CONTRACT_H_
#define CONTRACT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <dovecave/value.h>

#define DC_PATH_HELLO     "dc/hello"
#define DC_PATH_TELEMETRY "dc/t"
#define DC_PATH_STATE     "dc/s"
#define DC_PATH_CONFIG    "dc/cfg"
#define DC_PATH_COMMAND   "dc/cmd"

#define DC_ID_LEN           16
#define DC_DIGEST_LEN       8
#define DC_VERSION_MAX      40
#define DC_RECORDS_MAX      16
#define DC_VALUES_MAX       16
#define DC_CHANNEL_MAX      12
#define DC_TEXT_MAX         32
#define DC_DETAIL_MAX       64
#define DC_CONFIG_MAX       800
#define DC_IDENTIFY_MAX_S   300
#define DC_IDENTIFY_DEFAULT 30

/* Values of the key reset-reason. */
enum dc_reset {
	DC_RESET_POWER_ON = 0,
	DC_RESET_PIN = 1,
	DC_RESET_SOFTWARE = 2,
	DC_RESET_WATCHDOG = 3,
	DC_RESET_BROWNOUT = 4,
	DC_RESET_FAULT = 5,
	DC_RESET_UPDATE = 6,
	DC_RESET_UNKNOWN = 255,
};

struct dc_hello {
	uint8_t enrolment_id[DC_ID_LEN];
	uint8_t class_id[DC_ID_LEN];
	const char *fw_version;
	uint32_t fw_sequence;
	uint8_t fw_digest[DC_DIGEST_LEN];
	uint32_t boot;
	uint32_t reset;
	uint64_t config_version;
	bool has_uptime;
	uint32_t uptime_s;
};

struct dc_hello_answer {
	bool has_time;
	uint64_t time;
	bool has_interval;
	uint32_t interval_s;
};

struct dc_record {
	uint32_t seq;
	uint32_t age_s;
	const struct dovecave_value *values;
	size_t count;
};

/* Codes of a state message. */
enum dc_state {
	DC_STATE_CONFIG_APPLIED = 1,
	DC_STATE_RECORDS_DROPPED = 5,
};

struct dc_config {
	uint64_t version;
	/* Points into the message. */
	const uint8_t *content;
	size_t content_len;
};

enum dc_command_code { DC_IDENTIFY = 1, DC_REBOOT = 2, DC_REPORT = 3 };

struct dc_command {
	enum dc_command_code command;
	uint32_t seconds;
};

/*
 * The encoders return the length, or -1 if the message breaks a rule of the contract or does not
 * fit into cap bytes.
 */
int dc_encode_hello(uint8_t *out, size_t cap, const struct dc_hello *h);
/* The channels of a record must be in order: shorter names first, then by their bytes. */
int dc_encode_telemetry(uint8_t *out, size_t cap, uint32_t boot, const struct dc_record *records,
			size_t count);
int dc_encode_state(uint8_t *out, size_t cap, uint32_t boot, uint32_t seq, uint32_t code,
		    const uint8_t *detail, size_t detail_len);
int dc_encode_uint(uint8_t *out, size_t cap, uint64_t value);
/* reason 0: applied. Another value: rejected with this reason. */
int dc_encode_config_answer(uint8_t *out, size_t cap, uint64_t version, int32_t reason);

/* The decoders return false for a malformed message. Unknown integer keys are ignored. */
bool dc_decode_hello_answer(const uint8_t *data, size_t len, struct dc_hello_answer *out);
bool dc_decode_config(const uint8_t *data, size_t len, struct dc_config *out);
bool dc_decode_command(const uint8_t *data, size_t len, struct dc_command *out);
/* The rules that all messages share: one map, ascending integer keys, shortest integers. */
bool dc_well_formed(const uint8_t *data, size_t len);

/* Default configuration: {"interval_s": 15..86400}. A missing name has its default. */
#define DC_INTERVAL_DEFAULT_S 60
#define DC_INTERVAL_MIN_S     15
#define DC_INTERVAL_MAX_S     86400

/* Reasons for a rejected configuration. */
#define DC_REASON_MALFORMED -1
#define DC_REASON_NAME      -2
#define DC_REASON_VALUE     -3
#define DC_REASON_STORAGE   -4

/* Returns 0 or the reason. The output is unchanged after a rejection. */
int32_t dc_product_config(const uint8_t *content, size_t len, uint32_t *interval_s);

#endif
