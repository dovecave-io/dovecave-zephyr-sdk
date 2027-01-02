/* SPDX-License-Identifier: Apache-2.0 */
#ifndef DOVECAVE_INTERNAL_H_
#define DOVECAVE_INTERNAL_H_

#include <stdbool.h>
#include <stdint.h>

#include <courier/client.h>

#include "contract.h"

/* Reason of the last reset, enum dc_reset. Clears the reason in the hardware. */
uint32_t device_reset_reason(void);

/*
 * First bytes of the SHA-256 of the running image: the signed image with its TLVs in the slot of
 * MCUboot. Zeros without MCUboot.
 */
int device_image_digest(uint8_t digest[DC_DIGEST_LEN]);

/* What the sender of a message does after the answer of the server. */
enum answer {
	ANSWER_STORED,
	/* The same message would get the same answer. */
	ANSWER_REFUSED,
	/* Sends the message again, at *again of client_answer() or later. */
	ANSWER_REPEAT,
};

/* For api.c. Introduces the device to the server if nobody did in this start. 0: a message may go out. */
int client_introduce(void);
/* True after the server confirmed the hello of this start, so it knows the running firmware. */
bool client_accepted(void);
/* A message of the product counts for the least time between two messages. */
void client_message_queued(void);
/* Courier thread. Also notes that the device is not active. */
enum answer client_answer(const struct courier_result *result, int64_t *again);
/* Thread of the SDK, while the server accepts the device: sends the messages that wait. */
void api_repeat(void);

/* Blinks the LEDs for the given time. 0 stops it. Returns at once. */
void identify_led_init(void);
void identify_led(uint32_t seconds);

#endif
