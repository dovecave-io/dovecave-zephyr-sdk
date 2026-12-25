/*
 * The command "identify" with the LEDs of the board: led0, led1 and led2 of the devicetree.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>

#include "internal.h"

#define BLINK_MS 250

static const struct gpio_dt_spec leds[] = {
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led0), gpios, {0}),
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led1), gpios, {0}),
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led2), gpios, {0}),
};
static atomic_t blinks_left;

/* All colours together are white on an RGB LED. led1 is green on the Thingy:53. */
static void leds_set(bool on)
{
	for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
		if (leds[i].port != NULL && (i == 1 || !IS_ENABLED(CONFIG_DOVECAVE_IDENTIFY_GREEN))) {
			(void)gpio_pin_set_dt(&leds[i], on ? 1 : 0);
		}
	}
}

static void blink_fn(struct k_work *work)
{
	atomic_val_t left = atomic_get(&blinks_left);

	leds_set(left % 2 != 0);
	if (left > 0) {
		atomic_dec(&blinks_left);
		(void)k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(BLINK_MS));
	}
}
static K_WORK_DELAYABLE_DEFINE(blink, blink_fn);

void identify_led(uint32_t seconds)
{
	/* An odd number starts with the LED on. */
	atomic_set(&blinks_left, seconds == 0 ? 0 : (atomic_val_t)(seconds * 1000 / BLINK_MS) - 1);
	(void)k_work_reschedule(&blink, K_NO_WAIT);
}

void identify_led_init(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
		if (leds[i].port != NULL && gpio_is_ready_dt(&leds[i])) {
			(void)gpio_pin_configure_dt(&leds[i], GPIO_OUTPUT_INACTIVE);
		}
	}
}
