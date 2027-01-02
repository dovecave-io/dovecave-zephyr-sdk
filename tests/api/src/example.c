/*
 * The description "example" of the vectors, with the macros of the SDK. tests/api/run.py compares
 * the description in zephyr.elf with the document of the vectors.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <dovecave/api.h>

#include "example.h"

struct example example;

DOVECAVE_MESSAGE(temperature, "temperature", "Temperature",
		 "The device measures each minute and sends the values.",
		 DECIMAL(temperature, REQUIRED, 2, -40, 125, "°C"),
		 DECIMAL(humidity, OPTIONAL, 1, 0, 100, "%"));

DOVECAVE_MESSAGE(button, "button", "Button pressed", "A person pressed the button.",
		 INTEGER(count, REQUIRED, 1, 9007199254740991));

DOVECAVE_PUT(set_led, "led", "Set the light",
	     "Switches the light on or off. A field that is absent keeps its value.",
	     YES_NO(on, REQUIRED),
	     CHOICE(colour, OPTIONAL, red, green, blue),
	     INTEGER(brightness, OPTIONAL, 0, 100, "%"))
{
	BUILD_ASSERT(set_led_colour_red == 0 && set_led_colour_blue == 2);

	example.puts++;
	if (example.result != 0) {
		return example.result;
	}
	example.on = in->on;
	if (in->has_colour) {
		example.colour = in->colour;
	}
	if (in->has_brightness) {
		example.brightness = in->brightness;
	}
	return 0;
}

DOVECAVE_GET(get_led, "led", "Read the light", "The present state of the light.",
	     YES_NO(on, REQUIRED),
	     CHOICE(colour, REQUIRED, red, green, blue),
	     INTEGER(brightness, REQUIRED, 0, 100, "%"))
{
	out->on = example.on;
	out->colour = example.colour;
	out->brightness = example.wrong_answer ? 101 : example.brightness;
	return example.result;
}

DOVECAVE_POST(restart, "restart", "Restart the device",
	      "The device sends its answer first, then it restarts.")
{
	example.restarts++;
	return example.result;
}

DOVECAVE_POST(show, "display/show", "Show a text", "Shows a text on the display for a time.",
	      TEXT(text, REQUIRED, 1, 32),
	      INTEGER(seconds, REQUIRED, -1, 3600, "s"))
{
	example.shows++;
	strcpy(example.text, in->text);
	example.seconds = in->seconds;
	return example.result;
}

int example_temperature(double t, const double *humidity)
{
	struct temperature values = {.temperature = t, .has_humidity = humidity != NULL};

	if (humidity != NULL) {
		values.humidity = *humidity;
	}
	return dovecave_send(temperature, &values);
}

int example_button(int64_t count)
{
	return dovecave_send(button, &(struct button){.count = count});
}
