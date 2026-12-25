/*
 * Dovecave client without a radio: the test takes the messages in the place of the server and gives
 * the answers. It also writes the records of a device in the field before the start.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/kvss/nvs.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#include <courier/client.h>
#include <courier/courier_rs.h>
#include <dovecave/dovecave.h>

#define CODE(class, detail) ((class) << 5 | (detail))

/* A radio without a listener. */
int courier_port_ble_init(void)
{
	return 0;
}
int courier_port_ble_advertise(const struct courier_adv_set *sets, size_t count)
{
	ARG_UNUSED(sets);
	ARG_UNUSED(count);
	return 0;
}
int courier_port_ble_rotate_address(void)
{
	return 0;
}
int courier_port_ble_notify(const uint8_t *frame, size_t len)
{
	ARG_UNUSED(frame);
	ARG_UNUSED(len);
	return -ENOTCONN;
}
int courier_port_ble_disconnect(void)
{
	return 0;
}

/* --- The server ---------------------------------------------------------------------------- */

struct sent {
	char path[16];
	uint8_t payload[512];
	size_t len;
	courier_result_cb result;
	void *user_data;
};
K_MSGQ_DEFINE(messages, sizeof(struct sent), 8, 8);
static struct sent last;

int __wrap_courier_client_send_message(const struct courier_message *m)
{
	static struct sent s;

	zassert_true(m->payload_len <= sizeof(s.payload));
	memset(&s, 0, sizeof(s));
	strncpy(s.path, m->path, sizeof(s.path) - 1);
	memcpy(s.payload, m->payload, m->payload_len);
	s.len = m->payload_len;
	s.result = m->result;
	s.user_data = m->user_data;
	return k_msgq_put(&messages, &s, K_NO_WAIT);
}

static void expect(const char *path)
{
	zassert_ok(k_msgq_get(&messages, &last, K_SECONDS(5)), "no message for %s", path);
	zassert_str_equal(last.path, path);
}

static void nothing(k_timeout_t time)
{
	struct sent s;

	zassert_not_equal(k_msgq_get(&messages, &s, time), 0, "a message to %s", s.path);
}

static void answer(uint8_t code)
{
	struct courier_result r = {.code = code};

	last.result(&r, last.user_data);
}

static bool contains(const void *data, size_t len)
{
	for (size_t i = 0; i + len <= last.len; i++) {
		if (memcmp(&last.payload[i], data, len) == 0) {
			return true;
		}
	}
	return false;
}

static uint8_t request(const char *path, const uint8_t *payload, size_t len,
		       struct courier_response *response)
{
	const struct courier_request req = {
		.code = COURIER_CODE_POST, .path = path, .payload = payload, .payload_len = len};
	static uint8_t buffer[64];

	*response = (struct courier_response){.payload = buffer, .payload_cap = sizeof(buffer)};
	STRUCT_SECTION_FOREACH(courier_resource, r) {
		if (strcmp(r->path, path) == 0) {
			return r->handler(&req, response, r->user_data);
		}
	}
	return COURIER_CODE_NOT_FOUND;
}

/* --- The application ------------------------------------------------------------------------- */

static int marker;
static int measured;
static bool wrong_name;
static uint32_t identify_s = UINT32_MAX;

static size_t measure(struct dovecave_value *values, size_t max, void *user_data)
{
	zassert_equal_ptr(user_data, &marker);
	zassert_equal(max, CONFIG_DOVECAVE_VALUES_MAX);
	measured++;
	/* Not in the order of the contract. */
	values[0] = (struct dovecave_value){
		.channel = "temperature", .type = DOVECAVE_FLOAT, .f = 21.5f};
	values[1] = (struct dovecave_value){
		.channel = wrong_name ? "Humidity" : "humidity", .type = DOVECAVE_INT, .i = 40};
	return 2;
}

static void identify(uint32_t seconds, void *user_data)
{
	zassert_equal_ptr(user_data, &marker);
	identify_s = seconds;
}

/* The records of a device with the first version of this code: samples/dovecave 0.1 to 0.5. */
static void records_of_the_field(void)
{
	static const uint8_t ids[32] = {[0 ... 15] = 0xa1, [16 ... 31] = 0xb2};
	static const uint8_t boot[4] = {41};
	/* Version 7, interval 120. */
	static const uint8_t settings[12] = {7, 0, 0, 0, 0, 0, 0, 0, 120};
	struct nvs_fs fs = {
		.flash_device = PARTITION_DEVICE(dovecave_partition),
		.offset = PARTITION_OFFSET(dovecave_partition),
		.sector_size = 4096,
		.sector_count = 6,
	};

	zassert_ok(nvs_mount(&fs));
	zassert_equal(nvs_write(&fs, 1, ids, sizeof(ids)), sizeof(ids));
	zassert_equal(nvs_write(&fs, 2, boot, sizeof(boot)), sizeof(boot));
	zassert_equal(nvs_write(&fs, 3, settings, sizeof(settings)), sizeof(settings));
}

ZTEST(dovecave, test_1_start)
{
	static const struct dovecave_config config = {
		.measure = measure, .identify = identify, .user_data = &marker};
	const struct dovecave_value v = {.channel = "a", .type = DOVECAVE_INT};
	const struct dovecave_ids ids = {0};
	struct dovecave_status s;

	zassert_equal(dovecave_record(&v, 1), -EAGAIN);
	zassert_equal(dovecave_ids_set(&ids), -EAGAIN);
	records_of_the_field();
	zassert_ok(dovecave_start(&config));
	zassert_equal(dovecave_start(&config), -EALREADY);
	dovecave_status_get(&s);
	zassert_true(s.has_ids);
	zassert_false(s.accepted);
	zassert_equal(s.boot, 42);
	zassert_equal(s.config_version, 7);
	zassert_equal(s.interval_s, 120);
}

ZTEST(dovecave, test_2_hello)
{
	static const uint8_t enrolment[16] = {[0 ... 15] = 0xa1};
	static const uint8_t class[16] = {[0 ... 15] = 0xb2};
	struct dovecave_status s;

	expect("dc/hello");
	zassert_true(contains(enrolment, 16) && contains(class, 16) && contains("3.0.1", 5));
	/* No measurement leaves the device before the server accepted it. */
	nothing(K_SECONDS(20));
	/* 4.29: again after five minutes. */
	answer(CODE(4, 29));
	nothing(K_SECONDS(290));
	k_sleep(K_SECONDS(12));
	expect("dc/hello");
	answer(CODE(2, 4));
	dovecave_status_get(&s);
	zassert_true(s.accepted);
	zassert_equal(s.hello_code, CODE(2, 4));
}

ZTEST(dovecave, test_3_measurements)
{
	static const uint8_t names[] = "\x68humidity\x18\x28\x6btemperature";
	struct dovecave_status s;

	expect("dc/t");
	zassert_true(contains(names, sizeof(names) - 1), "order of the channels");
	dovecave_status_get(&s);
	zassert_true(s.records >= 1);
	/* The server has no place: the device keeps the values. */
	answer(CODE(5, 3));
	dovecave_status_get(&s);
	zassert_true(s.records >= 1);
	k_sleep(K_SECONDS(62));
	expect("dc/t");
	answer(CODE(2, 4));
	k_sleep(K_SECONDS(1));
	dovecave_status_get(&s);
	zassert_equal(s.records, 0);
}

ZTEST(dovecave, test_4_record)
{
	struct dovecave_value v[5] = {
		{.channel = "door", .type = DOVECAVE_BOOL, .i = 1},
		{.channel = "door", .type = DOVECAVE_BOOL, .i = 0},
	};
	struct dovecave_status s;

	zassert_equal(dovecave_record(NULL, 1), -EINVAL);
	zassert_equal(dovecave_record(v, 0), -EINVAL);
	zassert_equal(dovecave_record(v, 5), -EINVAL);
	zassert_equal(dovecave_record(v, 2), -EINVAL, "a name twice");
	v[0].channel = "Door";
	zassert_equal(dovecave_record(v, 1), -EINVAL);
	v[0].channel = NULL;
	zassert_equal(dovecave_record(v, 1), -EINVAL);
	v[0] = (struct dovecave_value){.channel = "state", .type = DOVECAVE_TEXT,
				       .text = "a text with more than 32 characters"};
	zassert_equal(dovecave_record(v, 1), -EINVAL);
	dovecave_status_get(&s);
	zassert_equal(s.records, 0);

	/* A function measure with a wrong name does not stop the later measurements. */
	wrong_name = true;
	measured = 0;
	k_sleep(K_SECONDS(125));
	wrong_name = false;
	zassert_true(measured >= 1);
	dovecave_status_get(&s);
	zassert_equal(s.records, 0);

	v[0] = (struct dovecave_value){.channel = "door", .type = DOVECAVE_BOOL, .i = 1};
	zassert_ok(dovecave_record(v, 1));
	expect("dc/t");
	zassert_true(contains("\x64" "door" "\xf5", 6));
	/* Four places. The oldest ones go, and the server gets the number. */
	for (int i = 0; i < 5; i++) {
		zassert_ok(dovecave_record(v, 1));
	}
	answer(CODE(2, 4));
	dovecave_status_get(&s);
	zassert_equal(s.records, 4);
	expect("dc/s");
	answer(CODE(2, 4));
	k_sleep(K_SECONDS(62));
	expect("dc/t");
	answer(CODE(2, 4));
}

ZTEST(dovecave, test_5_requests)
{
	/* {1: 1, 2: 5}: identify for 5 seconds. */
	static const uint8_t command[] = {0xa2, 0x01, 0x01, 0x02, 0x05};
	/* {1: 8, 2: << {"interval_s": 30} >>} */
	static const uint8_t config[] = "\xa2\x01\x08\x02\x4e\xa1\x6ainterval_s\x18\x1e";
	static const uint8_t wrong[] = "\xa2\x01\x09\x02\x4e\xa1\x6ainterval_x\x18\x1e";
	struct courier_response response;
	struct dovecave_status s;

	zassert_equal(request("dc/cmd", command, sizeof(command), &response), COURIER_CODE_CHANGED);
	zassert_equal(identify_s, 5);
	zassert_equal(request("dc/cmd", command, 2, &response), COURIER_CODE_BAD_REQUEST);

	zassert_equal(request("dc/cfg", config, sizeof(config) - 1, &response),
		      COURIER_CODE_CHANGED);
	dovecave_status_get(&s);
	zassert_equal(s.config_version, 8);
	zassert_equal(s.interval_s, 30);
	expect("dc/s");
	answer(CODE(2, 4));
	/* The answer has the version in use and the reason -2. The device keeps its configuration. */
	zassert_equal(request("dc/cfg", wrong, sizeof(wrong) - 1, &response), COURIER_CODE_CHANGED);
	zassert_equal(response.payload_len, 7);
	zassert_mem_equal(response.payload, "\xa3\x01\x08\x02\x01\x03\x21", 7);
	dovecave_status_get(&s);
	zassert_equal(s.config_version, 8);
	zassert_equal(s.interval_s, 30);
}

ZTEST(dovecave, test_6_not_active)
{
	k_msgq_purge(&messages);
	dovecave_hello();
	do {
		zassert_ok(k_msgq_get(&messages, &last, K_SECONDS(5)));
	} while (strcmp(last.path, "dc/hello") != 0);
	/* 4.03: one hello per day, nothing else. */
	answer(CODE(4, 3));
	k_sleep(K_SECONDS(1));
	k_msgq_purge(&messages);
	nothing(K_HOURS(23));
	k_sleep(K_HOURS(2));
	expect("dc/hello");
}

ZTEST_SUITE(dovecave, NULL, NULL, NULL, NULL, NULL);
