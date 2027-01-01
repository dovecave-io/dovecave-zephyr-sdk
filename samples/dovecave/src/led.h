/* SPDX-License-Identifier: Apache-2.0 */
#ifndef LED_H_
#define LED_H_

#include <stdint.h>

/* Prepares the LEDs of the board. led.c has the functions GET /led and PUT /led. */
void led_init(void);

/* The command "identify" of Dovecave: blinks for the time and then shows the light again. */
void led_identify(uint32_t seconds, void *user_data);

#endif
