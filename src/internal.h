/* SPDX-License-Identifier: Apache-2.0 */
#ifndef DOVECAVE_INTERNAL_H_
#define DOVECAVE_INTERNAL_H_

#include <stdint.h>

#include "contract.h"

/* Reason of the last reset, enum dc_reset. Clears the reason in the hardware. */
uint32_t device_reset_reason(void);

/*
 * First bytes of the SHA-256 of the running image: the signed image with its TLVs in the slot of
 * MCUboot. Zeros without MCUboot.
 */
int device_image_digest(uint8_t digest[DC_DIGEST_LEN]);

/* Blinks the LEDs for the given time. 0 stops it. Returns at once. */
void identify_led_init(void);
void identify_led(uint32_t seconds);

#endif
