/*
 * Dovecave SDK for Zephyr: a device for the server Dovecave.
 *
 * The SDK introduces the device to the server, sends its measurements, applies the configuration and
 * executes the commands. It uses the Courier library for the way to the server. An application gives
 * the SDK a function that measures:
 *
 *	static size_t measure(struct dovecave_value *values, size_t max, void *user_data)
 *	{
 *		values[0] = (struct dovecave_value){
 *			.channel = "temperature", .type = DOVECAVE_FLOAT, .f = read_sensor()};
 *		return 1;
 *	}
 *
 *	int main(void)
 *	{
 *		static const struct dovecave_config config = {.measure = measure};
 *
 *		return dovecave_start(&config);
 *	}
 *
 * docs/messages.md describes the messages.
 *
 * Experimental. The protocol and this implementation have no cryptographic review.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_DOVECAVE_H_
#define DOVECAVE_DOVECAVE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <dovecave/value.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup dovecave Dovecave client
 *
 * The functions may be called from any thread, but not from an interrupt.
 * @{
 */

/** Functions of the application. Each one may be NULL. The structure must stay valid. */
struct dovecave_config {
	/**
	 * Measures. Runs in the thread of the SDK, after the start and then once per interval of the
	 * configuration. It may block for some seconds.
	 *
	 * @param values  place for the values, in any order
	 * @param max     CONFIG_DOVECAVE_VALUES_MAX
	 * @return number of values, 0 for no measurement
	 */
	size_t (*measure)(struct dovecave_value *values, size_t max, void *user_data);
	/**
	 * Makes the device visible or audible for the time, 0 to 300 seconds. 0 ends it. Runs in the
	 * Courier thread and must return at once. NULL: the LEDs of the board blink, see
	 * CONFIG_DOVECAVE_IDENTIFY_LED.
	 */
	void (*identify)(uint32_t seconds, void *user_data);
	/**
	 * Applies a configuration from the server. The dashboard has it as JSON, the device gets it
	 * as CBOR. NULL: the SDK takes {"interval_s": 15..86400} and refuses other names.
	 *
	 * Runs in the Courier thread. Store the settings of the application before the return: the
	 * server does not send an accepted configuration again. After a failure of the storage of the
	 * SDK the same configuration comes again.
	 *
	 * @param interval_s  seconds between two measurements. The function may change it. The SDK
	 *                    stores it. 15 to 86400.
	 * @return 0, or the reason for the refusal, a negative number. The dashboard shows it. The SDK
	 *         uses -1 malformed, -2 unknown name, -3 wrong value and -4 storage.
	 */
	int32_t (*configure)(const uint8_t *cbor, size_t len, uint32_t *interval_s, void *user_data);
	/**
	 * Tests a new image after its trial boot, when Dovecave has answered the device. Runs in the
	 * thread of the SDK. false brings the previous image back. The time is limited, see
	 * CONFIG_DOVECAVE_FW_TRIAL_TIMEOUT_S.
	 */
	bool (*self_test)(void *user_data);
	/** Passed to every function. */
	void *user_data;
};

/**
 * Starts the SDK, Bluetooth and Courier. The function returns before the device has a connection.
 *
 * Do not call courier_client_start() in the application. The other functions of courier/client.h
 * work as usual, for messages of the application.
 *
 * @param config  may be NULL
 * @retval -EALREADY  started before
 * @return 0, or a negative errno value of the storage
 */
int dovecave_start(const struct dovecave_config *config);

/**
 * Adds a measurement outside of the interval, for example after an event. It waits in the RAM until
 * the server has it. If CONFIG_DOVECAVE_RECORDS_MAX measurements wait, the oldest one is deleted, and
 * the server gets their number.
 *
 * @retval -EINVAL  no value, too many values, a wrong name, a name twice, or too large for a message
 * @retval -EAGAIN  before dovecave_start()
 */
int dovecave_record(const struct dovecave_value *values, size_t count);

/** Identifiers of the device from the provisioning file of the product. */
struct dovecave_ids {
	uint8_t enrolment_id[16];
	/** The file has the name suit_class_id for it. */
	uint8_t class_id[16];
};

/** Stores the identifiers and introduces the device again. scripts/provision.py uses the shell. */
int dovecave_ids_set(const struct dovecave_ids *ids);

struct dovecave_status {
	bool has_ids;
	/** The server accepted the device in this start. */
	bool accepted;
	/** Number of this start. */
	uint32_t boot;
	uint64_t config_version;
	uint32_t interval_s;
	/** Measurements that wait. */
	size_t records;
	/** CoAP code of the last answer to the message hello, 0 without an answer. */
	uint8_t hello_code;
};

void dovecave_status_get(struct dovecave_status *out);

/** Introduces the device again, for example after a change in the dashboard. */
void dovecave_hello(void);

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* DOVECAVE_DOVECAVE_H_ */
