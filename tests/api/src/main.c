/*
 * Functions and messages of the product (dovecave/api.h) without a radio. The test calls the
 * resources as Courier does. It sends messages into the real queue of Courier, and takes the place
 * of the server for the answers.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include <courier/client.h>
#include <courier/courier_rs.h>
#include <courier/extension.h>
#include <dovecave/dovecave.h>

#include "contents.h"
#include "example.h"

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
	char path[72];
	uint8_t payload[512];
	size_t len;
	int32_t format;
	uint32_t lifetime_s;
	courier_result_cb result;
	void *user_data;
};
K_MSGQ_DEFINE(messages, sizeof(struct sent), 16, 8);
static struct sent last;
/* true: the message goes into the queue of Courier and not to the test. */
static bool real_queue;

int __real_courier_client_send_message(const struct courier_message *m);

int __wrap_courier_client_send_message(const struct courier_message *m)
{
	static struct sent s;

	if (real_queue) {
		return __real_courier_client_send_message(m);
	}
	zassert_true(m->payload_len <= sizeof(s.payload));
	memset(&s, 0, sizeof(s));
	strncpy(s.path, m->path, sizeof(s.path) - 1);
	memcpy(s.payload, m->payload, m->payload_len);
	s.len = m->payload_len;
	s.format = m->format;
	s.lifetime_s = m->lifetime_s;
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
	struct courier_result r = {.status = code == 0 ? -ETIMEDOUT : 0, .code = code};

	last.result(&r, last.user_data);
}

static uint8_t buffer[64];

static uint8_t call(uint8_t method, const char *path, int32_t format, const void *payload,
		    size_t len, struct courier_response *response)
{
	const struct courier_request request = {.code = method,
						.path = path,
						.content_format = format,
						.payload = payload,
						.payload_len = len};
	uint8_t code = COURIER_CODE_NOT_FOUND;

	*response = (struct courier_response){.content_format = COURIER_FORMAT_NONE,
					      .payload = buffer,
					      .payload_cap = sizeof(buffer)};
	STRUCT_SECTION_FOREACH(courier_resource, r) {
		if (strcmp(r->path, path) == 0) {
			if (r->method == method) {
				return r->handler(&request, response, r->user_data);
			}
			code = COURIER_CODE_METHOD_NOT_ALLOWED;
		}
	}
	return code;
}

static uint8_t put(const char *cbor, size_t len)
{
	struct courier_response response;
	uint8_t code = call(COURIER_CODE_PUT, "led", COURIER_FORMAT_CBOR, cbor, len, &response);

	zassert_equal(response.payload_len, 0);
	return code;
}

static const struct courier_resource *resource(const char *path, uint8_t method)
{
	STRUCT_SECTION_FOREACH(courier_resource, r) {
		if (r->method == method && strcmp(r->path, path) == 0) {
			return r;
		}
	}
	return NULL;
}

/* --- Tests ------------------------------------------------------------------------------------ */

static void before(void *fixture)
{
	ARG_UNUSED(fixture);
	memset(&example, 0, sizeof(example));
}

ZTEST(api, test_1_vectors)
{
	size_t calls = 0;

	for (size_t i = 0; i < ARRAY_SIZE(contents); i++) {
		const char *entry = contents[i].entry;
		const bool is_put = strncmp(entry, "PUT /", 5) == 0;
		struct courier_response response;
		uint8_t code;

		if (!is_put && strncmp(entry, "POST /", 6) != 0) {
			continue;
		}
		calls++;
		memset(&example, 0, sizeof(example));
		code = call(is_put ? COURIER_CODE_PUT : COURIER_CODE_POST, strchr(entry, '/') + 1,
			    COURIER_FORMAT_CBOR, contents[i].cbor, contents[i].len, &response);
		zassert_equal(code, contents[i].valid ? COURIER_CODE_CHANGED : COURIER_CODE_BAD_REQUEST,
			      "%s, content %u: %u", entry, (unsigned int)i, code);
		/* A refused content never reaches the function. */
		zassert_equal(example.puts + example.shows + example.restarts,
			      contents[i].valid ? 1 : 0);
	}
	zassert_true(calls > 20);
}

ZTEST(api, test_2_functions)
{
	struct courier_response response;

	zassert_equal(put("\xa3\x01\xf5\x02\x02\x03\x18\x64", 8), COURIER_CODE_CHANGED);
	zassert_true(example.on && example.colour == 2 && example.brightness == 100);
	/* An absent field does not change the value. */
	zassert_equal(put("\xa1\x01\xf4", 3), COURIER_CODE_CHANGED);
	zassert_true(!example.on && example.colour == 2 && example.brightness == 100);

	zassert_equal(call(COURIER_CODE_GET, "led", COURIER_FORMAT_NONE, NULL, 0, &response),
		      COURIER_CODE_CONTENT);
	zassert_equal(response.content_format, COURIER_FORMAT_CBOR);
	zassert_equal(response.payload_len, 8);
	zassert_mem_equal(response.payload, "\xa3\x01\xf4\x02\x02\x03\x18\x64", 8);
	/* A GET has no content. */
	zassert_equal(call(COURIER_CODE_GET, "led", COURIER_FORMAT_CBOR, "\xa0", 1, &response),
		      COURIER_CODE_BAD_REQUEST);

	zassert_equal(call(COURIER_CODE_POST, "display/show", COURIER_FORMAT_CBOR,
			   "\xa2\x01\x62hi\x02\x20", 7, &response), COURIER_CODE_CHANGED);
	zassert_str_equal(example.text, "hi");
	zassert_equal(example.seconds, -1);
	zassert_equal(call(COURIER_CODE_POST, "restart", COURIER_FORMAT_CBOR, "\xa0", 1, &response),
		      COURIER_CODE_CHANGED);
	zassert_equal(example.restarts, 1);

	/* Another format, no function, another method. */
	zassert_equal(call(COURIER_CODE_POST, "restart", COURIER_FORMAT_TEXT, "\xa0", 1, &response),
		      COURIER_CODE_BAD_REQUEST);
	zassert_equal(example.restarts, 1);
	zassert_equal(call(COURIER_CODE_POST, "restarts", COURIER_FORMAT_CBOR, "\xa0", 1, &response),
		      COURIER_CODE_NOT_FOUND);
	zassert_equal(call(COURIER_CODE_GET, "restart", COURIER_FORMAT_NONE, NULL, 0, &response),
		      COURIER_CODE_METHOD_NOT_ALLOWED);
	/* A message is no function. */
	zassert_equal(call(COURIER_CODE_POST, "button", COURIER_FORMAT_CBOR, "\xa1\x01\x01", 3,
			   &response), COURIER_CODE_NOT_FOUND);

	zassert_equal(resource("led", COURIER_CODE_GET)->freshness_s, 0);
	zassert_equal(resource("led", COURIER_CODE_PUT)->freshness_s, COURIER_FRESH_STATE_S);
	zassert_equal(resource("restart", COURIER_CODE_POST)->freshness_s, COURIER_FRESH_ACTION_S);
}

ZTEST(api, test_3_results)
{
	static const struct {
		int result;
		uint8_t code;
	} codes[] = {{-EINVAL, CODE(4, 0)}, {-EBUSY, CODE(4, 9)}, {-EAGAIN, CODE(4, 9)},
		     {-EIO, CODE(5, 0)},    {1, CODE(5, 0)}};
	struct courier_response response;

	for (size_t i = 0; i < ARRAY_SIZE(codes); i++) {
		example.result = codes[i].result;
		zassert_equal(put("\xa1\x01\xf5", 3), codes[i].code);
		zassert_equal(call(COURIER_CODE_GET, "led", COURIER_FORMAT_NONE, NULL, 0, &response),
			      codes[i].code);
		zassert_equal(response.payload_len, 0);
	}
	/* The function answers with a value outside of the range. */
	example.result = 0;
	example.wrong_answer = true;
	zassert_equal(call(COURIER_CODE_GET, "led", COURIER_FORMAT_NONE, NULL, 0, &response),
		      CODE(5, 0));
	zassert_equal(response.payload_len, 0);
}

/* Public test vector: CRED_R of RFC 9529, Section 3. */
static const uint8_t cred_r[] = {
	0xa2, 0x02, 0x6b, 0x65, 0x78, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x2e, 0x65, 0x64, 0x75, 0x08,
	0xa1, 0x01, 0xa5, 0x01, 0x02, 0x02, 0x41, 0x32, 0x20, 0x01, 0x21, 0x58, 0x20, 0xbb, 0xc3,
	0x49, 0x60, 0x52, 0x6e, 0xa4, 0xd3, 0x2e, 0x94, 0x0c, 0xad, 0x2a, 0x23, 0x41, 0x48, 0xdd,
	0xc2, 0x17, 0x91, 0xa1, 0x2a, 0xfb, 0xcb, 0xac, 0x93, 0x62, 0x20, 0x46, 0xdd, 0x44, 0xf0,
	0x22, 0x58, 0x20, 0x45, 0x19, 0xe2, 0x57, 0x23, 0x6b, 0x2a, 0x0c, 0xe2, 0x02, 0x3f, 0x09,
	0x31, 0xf1, 0xf3, 0x86, 0xca, 0x7a, 0xfd, 0xa6, 0x4f, 0xcd, 0xe0, 0x10, 0x8c, 0x22, 0x4c,
	0x51, 0xea, 0xbf, 0x60, 0x72,
};

static void stored(const struct courier_result *result, void *user_data)
{
	ARG_UNUSED(result);
	ARG_UNUSED(user_data);
}

ZTEST(api, test_4_send)
{
	static const struct dovecave_ids ids = {{1}, {2}};
	const double humidity = 40.25;
	static struct sent hello;

	zassert_equal(example_button(1), -EAGAIN);
	zassert_ok(dovecave_start(NULL));
	k_sleep(K_SECONDS(2));
	zassert_equal(example_button(1), -ENOTCONN);
	zassert_ok(courier_identity_create("api-test", NULL));
	zassert_equal(courier_bind("example.edu", cred_r, sizeof(cred_r)), 0);
	k_sleep(K_SECONDS(1));
	/* The server must know who the device is first. */
	zassert_equal(example_button(1), -EAGAIN);
	nothing(K_NO_WAIT);
	zassert_ok(dovecave_ids_set(&ids));
	zassert_ok(example_temperature(21.3, NULL));
	expect("dc/hello");
	hello = last;
	/* The message overtakes the hello, and the server checks it with the earlier firmware. */
	expect("temperature");
	answer(CODE(4, 4));
	nothing(K_SECONDS(60));
	last = hello;
	answer(CODE(2, 4));
	expect("temperature");
	zassert_equal(last.format, COURIER_FORMAT_CBOR);
	zassert_equal(last.lifetime_s, 0, "72 hours");
	zassert_equal(last.len, 5);
	zassert_mem_equal(last.payload, "\xa1\x01\x19\x08\x52", 5);
	answer(CODE(2, 4));
	zassert_ok(example_temperature(-0.5, &humidity));
	expect("temperature");
	zassert_equal(last.len, 8);
	zassert_mem_equal(last.payload, "\xa2\x01\x38\x31\x02\x19\x01\x93", 8);
	answer(CODE(2, 4));

	/* A value outside of the range does not leave the device. */
	zassert_equal(example_temperature(125.01, NULL), -EINVAL);
	zassert_equal(example_button(0), -EINVAL);
	nothing(K_SECONDS(1));
}

ZTEST(api, test_5_repeat)
{
	/* Not stored, too many messages, no answer: the same content again. */
	static const struct {
		uint8_t code;
		int wait_s;
	} again[] = {{CODE(5, 3), 30}, {CODE(4, 29), 300}, {0, 120}};

	zassert_ok(example_button(7));
	expect("button");
	for (size_t i = 0; i < ARRAY_SIZE(again); i++) {
		answer(again[i].code);
		nothing(K_SECONDS(again[i].wait_s - 2));
		expect("button");
		zassert_mem_equal(last.payload, "\xa1\x01\x07", 3);
	}
	/* Two places: a third message has to wait. */
	zassert_ok(example_button(8));
	zassert_equal(example_button(9), -ENOSPC);
	answer(CODE(2, 4));
	zassert_ok(example_button(9));
	expect("button");
	/* Refused: the same content would get the same answer. */
	answer(CODE(4, 0));
	expect("button");
	zassert_mem_equal(last.payload, "\xa1\x01\x09", 3);
	answer(CODE(4, 4));
	nothing(K_SECONDS(400));
}

ZTEST(api, test_6_not_active)
{
	zassert_ok(example_button(5));
	expect("button");
	answer(CODE(4, 3));
	zassert_equal(example_button(6), -EACCES);
	nothing(K_HOURS(23));
	/* One hello per day. After the server accepted the device the message goes out. */
	zassert_ok(k_msgq_get(&messages, &last, K_HOURS(2)));
	zassert_str_equal(last.path, "dc/hello");
	nothing(K_SECONDS(60));
	answer(CODE(2, 4));
	expect("button");
	zassert_mem_equal(last.payload, "\xa1\x01\x05", 3);
	answer(CODE(2, 4));
	zassert_ok(example_button(6));
	expect("button");
	answer(CODE(2, 4));
}

static int send_in_courier_thread(void *arg)
{
	ARG_UNUSED(arg);
	return example_button(1);
}

/* The queue of Courier takes the message, and a message of the largest permitted size fits. */
ZTEST(api, test_7_queue)
{
	static const uint8_t largest[512];
	static const struct {
		const char *address;
		size_t content;
	} sizes[] = {
		/* DC_API_MESSAGE_MAX less the address with its end. */
		{"a", 475 - 2},
		{"a/b/c/d/e/f/g/h", 475 - 16},
		{"a234567890123/b234567890123/c234567890123/d234567890123/e234567", 475 - 64},
	};
	int before, r;

	real_queue = true;
	before = courier_extension_queued();
	zassert_ok(example_button(3));
	zassert_equal(courier_extension_queued(), before + 1);
	for (size_t i = 0; i < ARRAY_SIZE(sizes); i++) {
		r = courier_client_send(sizes[i].address, COURIER_FORMAT_CBOR, largest,
					sizes[i].content, stored, (void *)&sizes[i]);
		zassert_ok(r, "%s: %d", sizes[i].address, r);
	}
	zassert_equal(courier_extension_queued(), before + 4);
	zassert_equal(courier_extension_call(send_in_courier_thread, NULL), -EBUSY);
	zassert_equal(courier_extension_queued(), before + 4);
	real_queue = false;
}

ZTEST_SUITE(api, NULL, NULL, before, NULL, NULL);
