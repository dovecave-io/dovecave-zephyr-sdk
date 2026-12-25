/*
 * A measured value, as the messages of Dovecave carry it. Plain C without Zephyr.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_VALUE_H_
#define DOVECAVE_VALUE_H_

#include <stdint.h>

/** Kind of a value. */
enum dovecave_type { DOVECAVE_INT, DOVECAVE_FLOAT, DOVECAVE_BOOL, DOVECAVE_TEXT };

/**
 * One value of a measurement. The SDK keeps the pointers until the server has the value, so channel
 * and text must be constants.
 */
struct dovecave_value {
	/** Name of the channel, 1 to 12 characters: a-z, then a-z, 0-9 and '_'. */
	const char *channel;
	enum dovecave_type type;
	/** DOVECAVE_INT and DOVECAVE_BOOL. */
	int64_t i;
	/** DOVECAVE_FLOAT. Sent with 32 bits. */
	float f;
	/** DOVECAVE_TEXT, at most 32 characters. */
	const char *text;
};

#endif /* DOVECAVE_VALUE_H_ */
