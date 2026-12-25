/*
 * Dovecave sample: a complete device for the server Dovecave. The SDK does the work. This file has
 * the measurements: the environment sensor and the battery of the Thingy:53. A board without them
 * sends "uptime_s" and "test_value", a generated number.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/__assert.h>

#include <dovecave/dovecave.h>

#include "app_version.h"

LOG_MODULE_REGISTER(sample, LOG_LEVEL_INF);

#if defined(CONFIG_SENSOR) && DT_HAS_COMPAT_STATUS_OKAY(bosch_bme680)
#define ENVIRONMENT DEVICE_DT_GET(DT_COMPAT_GET_ANY_STATUS_OKAY(bosch_bme680))
#else
#define ENVIRONMENT NULL
#endif
#if defined(CONFIG_SENSOR) && DT_NODE_HAS_COMPAT_STATUS(DT_PATH(vbatt), voltage_divider, okay)
#define BATTERY DEVICE_DT_GET(DT_PATH(vbatt))
#else
#define BATTERY NULL
#endif

static const struct device *const environment = ENVIRONMENT;
static const struct device *const battery = BATTERY;

static bool fetch(const struct device *dev)
{
	int r;

	if (dev == NULL || !device_is_ready(dev)) {
		return false;
	}
	r = sensor_sample_fetch(dev);
	if (r != 0) {
		LOG_WRN("%s: %d", dev->name, r);
	}
	return r == 0;
}

static bool read_channel(const struct device *dev, enum sensor_channel channel, float *out)
{
	struct sensor_value v;

	if (sensor_channel_get(dev, channel, &v) != 0) {
		return false;
	}
	*out = (float)v.val1 + (float)v.val2 / 1000000.0f;
	return true;
}

static size_t measure(struct dovecave_value *values, size_t max, void *user_data)
{
	static uint32_t generated;
	bool air = fetch(environment), has_temperature;
	float temperature = 0, v;
	size_t n = 0;

	ARG_UNUSED(user_data);
	/* Largest number of values below: humidity, pressure, battery_mv, temperature. */
	__ASSERT_NO_MSG(max >= 4);

	has_temperature = air && read_channel(environment, SENSOR_CHAN_AMBIENT_TEMP, &temperature);
	if (air && read_channel(environment, SENSOR_CHAN_HUMIDITY, &v)) {
		values[n++] = (struct dovecave_value){.channel = "humidity", .type = DOVECAVE_FLOAT, .f = v};
	}
	if (air && read_channel(environment, SENSOR_CHAN_PRESS, &v)) {
		/* Kilopascal to hectopascal. */
		values[n++] = (struct dovecave_value){.channel = "pressure", .type = DOVECAVE_FLOAT, .f = v * 10.0f};
	}
	if (!has_temperature) {
		/* Not together with the values of the environment sensor. */
		n = 0;
		values[n++] = (struct dovecave_value){
			.channel = "uptime_s", .type = DOVECAVE_INT, .i = k_uptime_get() / MSEC_PER_SEC};
	}
	if (fetch(battery) && read_channel(battery, SENSOR_CHAN_VOLTAGE, &v)) {
		values[n++] = (struct dovecave_value){
			.channel = "battery_mv", .type = DOVECAVE_INT, .i = (int64_t)(v * 1000.0f)};
	}
	if (has_temperature) {
		values[n++] = (struct dovecave_value){
			.channel = "temperature", .type = DOVECAVE_FLOAT, .f = temperature};
	} else {
		values[n++] = (struct dovecave_value){
			.channel = "test_value", .type = DOVECAVE_INT, .i = generated++ % 100};
	}
	return n;
}

/* A product tests its own hardware here. Dovecave has already answered the new image. */
static bool self_test(void *user_data)
{
	ARG_UNUSED(user_data);
	if (IS_ENABLED(CONFIG_SAMPLE_TEST_NEVER_CONFIRM)) {
		LOG_WRN("test image: no confirmation");
		k_sleep(K_FOREVER);
	}
	return true;
}

int main(void)
{
	static const struct dovecave_config config = {
		.measure = measure,
		.self_test = self_test,
	};
	int r;

	LOG_INF("Dovecave sample %s. Experimental, no cryptographic review.",
		APP_VERSION_STRING);
	r = dovecave_start(&config);
	if (r != 0) {
		LOG_ERR("dovecave_start: %d", r);
	}
	return 0;
}
