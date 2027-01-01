/* SPDX-License-Identifier: Apache-2.0 */
#ifndef EXAMPLE_H_
#define EXAMPLE_H_

#include <stdbool.h>
#include <stdint.h>

/* What the functions of example.c got, and what they return. */
extern struct example {
	bool on;
	int colour;
	int64_t brightness;
	char text[40];
	int64_t seconds;
	int puts, shows, restarts;
	int result;
	bool wrong_answer;
} example;

int example_temperature(double temperature, const double *humidity);
int example_button(int64_t count);

#endif
