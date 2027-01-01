/*
 * The functions GET /led and PUT /led of the sample. The macros describe them, and Dovecave shows
 * the description as a page. A program calls them with JSON:
 *
 *	PUT .../call/led   {"on": true, "colour": "green"}
 *	GET .../call/led   {"on": true, "colour": "green"}
 *
 * The LED is the RGB LED of the Thingy:53: led0 red, led1 green, led2 blue in the devicetree. A
 * board with three single LEDs lights one of them per colour.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <dovecave/api.h>

#include "led.h"

LOG_MODULE_DECLARE(sample, LOG_LEVEL_INF);

#define BLINK_MS 250
/* Bit n is the LED n. */
#define RED   BIT(0)
#define GREEN BIT(1)
#define BLUE  BIT(2)
/* The names in the API. Add a new one at the end: the place is the number on the radio. */
#define COLOURS red, green, blue, white

static const struct gpio_dt_spec leds[] = {
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led0), gpios, {0}),
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led1), gpios, {0}),
	GPIO_DT_SPEC_GET_OR(DT_ALIAS(led2), gpios, {0}),
};

/* The functions run in the Courier thread, the blinking in the system work queue. */
static K_MUTEX_DEFINE(lock);
static bool light_on;
/* Place in COLOURS. */
static uint8_t light_colour;
static uint32_t blinks_left;

static int show(uint8_t colours)
{
	int result = 0;

	for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
		if (leds[i].port != NULL) {
			int r = gpio_pin_set_dt(&leds[i], (colours & BIT(i)) != 0 ? 1 : 0);

			result = r != 0 ? r : result;
		}
	}
	return result;
}

static int show_light_locked(void)
{
	static const uint8_t colours[] = {RED, GREEN, BLUE, RED | GREEN | BLUE};

	return show(light_on ? colours[light_colour] : 0);
}

DOVECAVE_GET(get_led, "led", "Read the light", "The present state of the light.",
	     YES_NO(on, REQUIRED),
	     CHOICE(colour, REQUIRED, COLOURS))
{
	k_mutex_lock(&lock, K_FOREVER);
	out->on = light_on;
	out->colour = light_colour;
	k_mutex_unlock(&lock);
	return 0;
}

DOVECAVE_PUT(set_led, "led", "Set the light",
	     "Switches the light on or off. Without a colour the light keeps its colour. After a "
	     "restart of the device the light is off.",
	     YES_NO(on, REQUIRED),
	     CHOICE(colour, OPTIONAL, COLOURS))
{
	int r = 0;

	k_mutex_lock(&lock, K_FOREVER);
	light_on = in->on;
	if (in->has_colour) {
		light_colour = in->colour;
	}
	/* The blinking ends with the new light. */
	if (blinks_left == 0) {
		r = show_light_locked();
	}
	k_mutex_unlock(&lock);
	LOG_INF("light %s, colour %u", in->on ? "on" : "off", light_colour);
	return r;
}

static void blink_fn(struct k_work *work)
{
	k_mutex_lock(&lock, K_FOREVER);
	if (blinks_left > 0) {
		blinks_left--;
		(void)show(blinks_left % 2 != 0 ? RED | GREEN | BLUE : 0);
		(void)k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(BLINK_MS));
	} else {
		(void)show_light_locked();
	}
	k_mutex_unlock(&lock);
}
static K_WORK_DELAYABLE_DEFINE(blink, blink_fn);

void led_identify(uint32_t seconds, void *user_data)
{
	ARG_UNUSED(user_data);
	k_mutex_lock(&lock, K_FOREVER);
	blinks_left = seconds * (MSEC_PER_SEC / BLINK_MS);
	k_mutex_unlock(&lock);
	(void)k_work_reschedule(&blink, K_NO_WAIT);
}

void led_init(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
		if (leds[i].port != NULL && gpio_is_ready_dt(&leds[i])) {
			(void)gpio_pin_configure_dt(&leds[i], GPIO_OUTPUT_INACTIVE);
		}
	}
}
