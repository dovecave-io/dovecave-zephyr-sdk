/*
 * Dovecave SDK for Zephyr: functions and messages of the product with their description.
 *
 * A function is a request of the server with GET, PUT or POST. A message goes from the device to
 * the server. Each one is described where it is defined:
 *
 *	DOVECAVE_PUT(set_led, "led", "Set the light",
 *		     "Switches the light on or off. A field that is absent keeps its value.",
 *		     YES_NO(on, REQUIRED),
 *		     CHOICE(colour, OPTIONAL, red, green, blue),
 *		     INTEGER(brightness, OPTIONAL, 0, 100, "%"))
 *	{
 *		if (in->has_colour && in->colour == set_led_colour_red) {
 *			...
 *		}
 *		return 0;
 *	}
 *
 *	DOVECAVE_MESSAGE(temperature, "temperature", "Temperature",
 *			 "The device sends the temperature every 5 minutes.",
 *			 DECIMAL(temperature, REQUIRED, 2, -40, 125, "°C"));
 *
 *	dovecave_send(temperature, &(struct temperature){.temperature = 21.3});
 *
 * The values are decoded and checked. The application never sees CBOR. The description is in the
 * file zephyr.elf only, in a section that is not loaded. docs/api.md describes the rules.
 *
 * Needs CONFIG_DOVECAVE_API=y. The macros are for C.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_API_H_
#define DOVECAVE_API_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/sys/util.h>
#include <zephyr/toolchain.h>

#include <courier/client.h>
#include <dovecave/api_macros.h>
#include <dovecave/api_types.h>
#include <dovecave/description.h>

#ifndef CONFIG_DOVECAVE_API
#error "dovecave/api.h needs CONFIG_DOVECAVE_API=y in prj.conf"
#endif
#ifdef __cplusplus
#error "The macros of dovecave/api.h are for C. Put the functions into a .c file."
#endif

/**
 * @defgroup dovecave_api Functions and messages of the product
 *
 * Common arguments of the four macros:
 *
 * _name         Name in C. The macro defines "struct <_name>" with the values.
 * _address      Address without a '/' at the start, for example "led" or "door/lock". The parts have
 *               a-z, 0-9, '-' and '_'. The first part is not "app", "dc" or "diag".
 * _title        Short title for persons, at most 63 bytes.
 * _description  Text for persons, one line, at most 511 bytes.
 * ...           The fields, at most 16. Add a new field at the end: the place is its key.
 *
 *	INTEGER(name, REQUIRED or OPTIONAL, least, largest[, unit])           int64_t
 *	DECIMAL(name, REQUIRED or OPTIONAL, places, least, largest[, unit])   double
 *	YES_NO(name, REQUIRED or OPTIONAL)                                    bool
 *	TEXT(name, REQUIRED or OPTIONAL, least length, largest length)        char[largest length + 1]
 *	CHOICE(name, REQUIRED or OPTIONAL, first, second, ...)                enum
 *
 * An optional field "x" has "bool has_x" beside it. A value "red" of the choice "colour" in the
 * function set_led has the constant set_led_colour_red. Lengths of a text count bytes. The names are
 * the names in JSON. They have a-z, 0-9 and '_' and are no keywords of C.
 *
 * The functions run in the Courier thread and return within a few milliseconds. They must not call
 * dovecave_send(). They return 0 or a negative value:
 *
 *	-EINVAL            The values do not fit together. Nothing happened. The caller gets 4.00.
 *	-EBUSY or -EAGAIN  The device cannot do this now. Nothing happened. The caller gets 4.09.
 *	other              The function failed. The caller gets 5.00.
 * @{
 */

/**
 * A function that reads. Write the body after the macro. It fills "out", a pointer to
 * struct <_name>, which starts with zeros. It must not change anything.
 */
#define DOVECAVE_GET(_name, _address, _title, _description, ...)                                   \
	DC_API_ENTRY(_name, DC_DESC_FUNCTION, DC_DESC_GET, _address, _title, _description,         \
		     __VA_ARGS__)                                                                  \
	BUILD_ASSERT(DC_API_COUNT(__VA_ARGS__) > 0, #_name ": a GET needs at least one field");    \
	BUILD_ASSERT(DC_API_CONTENT(__VA_ARGS__) <= DC_API_CONTENT_MAX,                            \
		     #_name ": the largest content has more than 900 bytes");                      \
	static int _name##_handler(struct _name *out);                                             \
	static uint8_t _name##_call(const struct courier_request *request,                         \
				    struct courier_response *response, void *user_data)            \
	{                                                                                          \
		struct _name values = {0};                                                         \
		int r = request->payload_len == 0 ? _name##_handler(&values) : -EINVAL;            \
                                                                                                   \
		ARG_UNUSED(user_data);                                                             \
		return dc_api_output(&_name##_entry, r, &values, response);                        \
	}                                                                                          \
	COURIER_RESOURCE_DEFINE(_name##_resource, _address, COURIER_CODE_GET, 0, _name##_call,     \
				NULL);                                                             \
	static int _name##_handler(struct _name *out)

/**
 * A function that sets a state. A newer call replaces one that waits. Write the body after the
 * macro. It gets "in", a pointer to struct <_name> with the values.
 */
#define DOVECAVE_PUT(_name, _address, _title, _description, ...)                                   \
	BUILD_ASSERT(DC_API_COUNT(__VA_ARGS__) > 0, #_name ": a PUT needs at least one field");    \
	DC_API_INPUT(_name, DC_DESC_PUT, COURIER_CODE_PUT, COURIER_FRESH_STATE_S, _address,        \
		     _title, _description, __VA_ARGS__)

/**
 * A function that starts an action. All calls run in their order. Each call runs once, also after a
 * loss of power. Write the body after the macro. It gets "in", a pointer to struct <_name>.
 */
#define DOVECAVE_POST(_name, _address, _title, _description, ...)                                  \
	DC_API_INPUT(_name, DC_DESC_POST, COURIER_CODE_POST, COURIER_FRESH_ACTION_S, _address,     \
		     _title, _description, __VA_ARGS__)

/** A message from the device. Send it with dovecave_send() in the same file. */
#define DOVECAVE_MESSAGE(_name, _address, _title, _description, ...)                               \
	DC_API_ENTRY(_name, DC_DESC_MESSAGE, DC_DESC_POST, _address, _title, _description,         \
		     __VA_ARGS__)                                                                  \
	BUILD_ASSERT(DC_API_CONTENT(__VA_ARGS__) + sizeof(_address) <= DC_API_MESSAGE_MAX,         \
		     #_name ": the message is too large. Content and address have at most 474 "    \
			    "bytes together");                                                     \
	static inline int _name##_send(const struct _name *values)                                 \
	{                                                                                          \
		return dc_api_send(&_name##_entry, values);                                        \
	}                                                                                          \
	BUILD_ASSERT(1)

/**
 * Sends a described message: dovecave_send(temperature, &values). "values" is a pointer to the
 * structure of the message.
 *
 * With 0 the message is in the flash memory. It survives a restart, and the SDK repeats it until
 * the server confirms it. It can arrive twice if an answer was lost. The server knows the time of
 * the receipt only. Add a field for the time of the measurement if your product needs it.
 *
 * Call it from any thread, but not from the system work queue, not from an interrupt and not from a
 * function of the product.
 *
 * @retval -EINVAL    a value does not match the description. The log names the field.
 * @retval -EAGAIN    before dovecave_start(), or the device did not introduce itself yet
 * @retval -ENOTCONN  the device has no server
 * @retval -EACCES    Dovecave does not accept this device. It asks again once per day.
 * @retval -ENOSPC    CONFIG_DOVECAVE_API_MESSAGES_MAX messages wait
 * @retval -EBUSY     called from a function of the product or from a callback of Courier
 */
#define dovecave_send(_name, ...) _name##_send(__VA_ARGS__)

/** @} */

/* --- Implementation of the macros ------------------------------------------------------------ */

/* Largest content of an entry. */
#define DC_API_CONTENT_MAX 900
/* The device accepts 512 bytes. A request needs up to 48 beside the content with a short address. */
#define DC_API_INPUT_MAX   467
/* The stack takes 512 bytes: options for the address and the format, and the content. */
#define DC_API_MESSAGE_MAX 475

int dc_api_send(const struct dc_api_entry *entry, const void *values);
bool dc_api_input(const struct dc_api_entry *entry, const struct courier_request *request,
		  void *values);
/* CoAP code for the result of a function. */
uint8_t dc_api_result(const struct dc_api_entry *entry, int result);
uint8_t dc_api_output(const struct dc_api_entry *entry, int result, const void *values,
		      struct courier_response *response);

#define DC_API_INPUT(_name, _method, _code, _fresh, _address, _title, _description, ...)           \
	DC_API_ENTRY(_name, DC_DESC_FUNCTION, _method, _address, _title, _description,             \
		     __VA_ARGS__)                                                                  \
	BUILD_ASSERT(DC_API_CONTENT(__VA_ARGS__) + sizeof(_address) <= DC_API_INPUT_MAX,           \
		     #_name ": the input is too large for one request. Content and address have "  \
			    "at most 466 bytes together");                                         \
	static int _name##_handler(const struct _name *in);                                        \
	static uint8_t _name##_call(const struct courier_request *request,                         \
				    struct courier_response *response, void *user_data)            \
	{                                                                                          \
		struct _name values;                                                               \
                                                                                                   \
		ARG_UNUSED(response);                                                              \
		ARG_UNUSED(user_data);                                                             \
		if (!dc_api_input(&_name##_entry, request, &values)) {                             \
			return COURIER_CODE_BAD_REQUEST;                                           \
		}                                                                                  \
		return dc_api_result(&_name##_entry, _name##_handler(&values));                    \
	}                                                                                          \
	COURIER_RESOURCE_DEFINE(_name##_resource, _address, _code, _fresh, _name##_call, NULL);    \
	static int _name##_handler(const struct _name *in)

/* The structure, the checks, the record for the description and the table for the device. */
#define DC_API_ENTRY(_name, _direction, _method, _address, _title, _description, ...)              \
	struct _name {                                                                             \
		FOR_EACH_IDX_FIXED_ARG(DC_API_MEMBER, (), _name, __VA_ARGS__)                      \
	};                                                                                         \
	BUILD_ASSERT(sizeof("" _address) > 1, #_name ": the address is missing");                  \
	BUILD_ASSERT(sizeof("" _address) <= 64, #_name ": the address has more than 63 bytes");    \
	BUILD_ASSERT(sizeof("" _title) > 1, #_name ": the title is missing");                      \
	BUILD_ASSERT(sizeof("" _title) <= 64, #_name ": the title has more than 63 bytes");        \
	BUILD_ASSERT(sizeof("" _description) > 1, #_name ": the description is missing");          \
	BUILD_ASSERT(sizeof("" _description) <= 512,                                               \
		     #_name ": the description has more than 511 bytes");                          \
	BUILD_ASSERT(DC_API_COUNT(__VA_ARGS__) <= DC_DESC_FIELDS_MAX,                              \
		     #_name ": more than 16 fields");                                              \
	FOR_EACH_IDX_FIXED_ARG(DC_API_CHECK, (), _name, __VA_ARGS__)                               \
	static const struct {                                                                      \
		struct dc_desc_entry entry;                                                        \
		struct dc_desc_field field[DC_API_COUNT(__VA_ARGS__)];                             \
	} _name##_record __attribute__((used, section(DC_DESC_SECTION "." #_name))) = {       \
		.entry = {.head = {.magic = {'D', 'C', 'A', '1'},                                  \
				   .size = sizeof(struct dc_desc_entry) +                          \
					   DC_API_COUNT(__VA_ARGS__) *                             \
						   sizeof(struct dc_desc_field),                   \
				   .kind = DC_DESC_KIND_ENTRY,                                     \
				   .fields = DC_API_COUNT(__VA_ARGS__)},                           \
			  .direction = (_direction),                                               \
			  .method = (_method),                                                     \
			  .address = "" _address,                                                  \
			  .title = "" _title,                                                      \
			  .description = "" _description},                                         \
		.field = {FOR_EACH_IDX_FIXED_ARG(DC_API_RECORD, (), _name, __VA_ARGS__)},          \
	};                                                                                         \
	static const struct dc_api_field _name##_fields[] = {                                      \
		FOR_EACH_IDX_FIXED_ARG(DC_API_TABLE, (), _name, __VA_ARGS__)};                     \
	static const struct dc_api_entry _name##_entry = {                                         \
		.address = "" _address,                                                            \
		.fields = _name##_fields,                                                          \
		.values_size = sizeof(struct _name),                                               \
		.count = DC_API_COUNT(__VA_ARGS__),                                                \
	};

/* Number of fields, and the bytes of the largest content. */
#define DC_API_COUNT(...)   (0 FOR_EACH_IDX_FIXED_ARG(DC_API_ONE, (), _, __VA_ARGS__))
#define DC_API_CONTENT(...) (1 FOR_EACH_IDX_FIXED_ARG(DC_API_BYTES, (), _, __VA_ARGS__))

/*
 * One field. _x is for example YES_NO(on, REQUIRED). DC_API_MEMBER(0, YES_NO(on, REQUIRED), set_led)
 * becomes DC_API_MEMBER_YES_NO(0, set_led, on, REQUIRED, , , ). An argument that is missing is
 * empty. No field becomes nothing, and another text becomes DC_API_MEMBER_UNKNOWN().
 */
#define DC_API_MEMBER(_i, _x, _n) DC_API_FIELD(DC_API_MEMBER_, _i, _n, _x)
#define DC_API_CHECK(_i, _x, _n)  DC_API_FIELD(DC_API_CHECK_, _i, _n, _x)
#define DC_API_RECORD(_i, _x, _n) DC_API_FIELD(DC_API_RECORD_, _i, _n, _x)
#define DC_API_TABLE(_i, _x, _n)  DC_API_FIELD(DC_API_TABLE_, _i, _n, _x)
#define DC_API_ONE(_i, _x, _n)    DC_API_FIELD(DC_API_ONE_, _i, _n, _x)
#define DC_API_BYTES(_i, _x, _n)  DC_API_FIELD(DC_API_BYTES_, _i, _n, _x)

#define DC_API_FIELD(_op, _i, _n, _x)                                                              \
	DC_API_CAT1(DC_API_CLASS_, DC_API_CAT2(IS_EMPTY(_x), DC_API_IS_PAREN(_x)))(_op, _i, _n, _x)
#define DC_API_CLASS_10(_op, _i, _n, _x)
#define DC_API_CLASS_01(_op, _i, _n, _x) _op##UNKNOWN(_i, _n, )
#define DC_API_CLASS_00(_op, _i, _n, _x)                                                           \
	DC_API_CAT3(DC_API_KNOWN_, DC_API_2ND(DC_API_IS_##_x, 0, 0))(_op, _i, _n, _x)
#define DC_API_KNOWN_0(_op, _i, _n, _x) _op##UNKNOWN(_i, _n, )
#define DC_API_KNOWN_1(_op, _i, _n, _x) DC_API_RUN(_op, _i, _n, DC_API_IS_##_x)
#define DC_API_RUN(...)                 DC_API_RUN_(__VA_ARGS__)
/* _one is the mark of DC_API_IS_. */
#define DC_API_RUN_(_op, _i, _n, _type, _one, ...) _op##_type(_i, _n, __VA_ARGS__)

#define DC_API_IS_INTEGER(...) INTEGER, 1, __VA_ARGS__
#define DC_API_IS_DECIMAL(...) DECIMAL, 1, __VA_ARGS__
#define DC_API_IS_YES_NO(...)  YES_NO, 1, __VA_ARGS__
#define DC_API_IS_TEXT(...)    TEXT, 1, __VA_ARGS__
#define DC_API_IS_CHOICE(...)  CHOICE, 1, __VA_ARGS__

#define DC_API_IS_PAREN(_x)   DC_API_2ND(DC_API_PAREN _x, 0, 0)
#define DC_API_PAREN(...)     ~, 1
#define DC_API_2ND(...)       DC_API_2ND_(__VA_ARGS__)
#define DC_API_2ND_(a, b, ...) b
#define DC_API_CAT1(a, b)     DC_API_CAT1_(a, b)
#define DC_API_CAT1_(a, b)    a##b
#define DC_API_CAT2(a, b)     DC_API_CAT2_(a, b)
#define DC_API_CAT2_(a, b)    a##b
#define DC_API_CAT3(a, b)     DC_API_CAT3_(a, b)
#define DC_API_CAT3_(a, b)    a##b
#define DC_API_CAT4(a, b)     DC_API_CAT4_(a, b)
#define DC_API_CAT4_(a, b)    a##b

/* The argument at a place, or nothing. */
#define DC_API_A1(...)                         DC_API_A1_(__VA_ARGS__, , , , , , , )
#define DC_API_A2(...)                         DC_API_A2_(__VA_ARGS__, , , , , , , )
#define DC_API_A3(...)                         DC_API_A3_(__VA_ARGS__, , , , , , , )
#define DC_API_A4(...)                         DC_API_A4_(__VA_ARGS__, , , , , , , )
#define DC_API_A5(...)                         DC_API_A5_(__VA_ARGS__, , , , , , , )
#define DC_API_A6(...)                         DC_API_A6_(__VA_ARGS__, , , , , , , )
#define DC_API_A7(...)                         DC_API_A7_(__VA_ARGS__, , , , , , , )
#define DC_API_A1_(a, ...)                     a
#define DC_API_A2_(a, b, ...)                  b
#define DC_API_A3_(a, b, c, ...)               c
#define DC_API_A4_(a, b, c, d, ...)            d
#define DC_API_A5_(a, b, c, d, e, ...)         e
#define DC_API_A6_(a, b, c, d, e, f, ...)      f
#define DC_API_A7_(a, b, c, d, e, f, g, ...)   g
#define DC_API_FROM3(...)                      DC_API_FROM3_(__VA_ARGS__, )
#define DC_API_FROM3_(a, b, ...)               __VA_ARGS__

#define DC_API_GIVEN(_x) (sizeof(STRINGIFY(_x)) > 1)
/* A name also for a field without one, so that the message about it is the only one. */
#define DC_API_ID(_x)    COND_CODE_1(IS_EMPTY(_x), (without_name), (_x))
/* 0 for an empty argument. */
#define DC_API_NUMBER(_x) (_x + 0)

#define DC_API_REQ(_x)     DC_API_REQ1(_x)
#define DC_API_REQ1(_x)    DC_API_REQ_##_x
#define DC_API_REQ_REQUIRED 1
#define DC_API_REQ_OPTIONAL 0
#define DC_API_REQ_         2

#define DC_API_HAS(_req, _id)        DC_API_CAT4(DC_API_HAS_, _req)(_id)
#define DC_API_HAS_REQUIRED(_id)
#define DC_API_HAS_OPTIONAL(_id)     bool UTIL_CAT(has_, _id);
#define DC_API_HAS_(_id)
#define DC_API_HAS_AT(_n, _req, _id) DC_API_CAT4(DC_API_HAS_AT_, _req)(_n, _id)
#define DC_API_HAS_AT_REQUIRED(_n, _id) DC_API_REQUIRED
#define DC_API_HAS_AT_OPTIONAL(_n, _id) offsetof(struct _n, UTIL_CAT(has_, _id))
#define DC_API_HAS_AT_(_n, _id)         DC_API_REQUIRED

/* Members of the structure. */
#define DC_API_MEMBER_(_type, ...)                                                                 \
	DC_API_HAS(DC_API_A2(__VA_ARGS__), DC_API_ID(DC_API_A1(__VA_ARGS__)))                      \
	_type DC_API_ID(DC_API_A1(__VA_ARGS__))
#define DC_API_MEMBER_INTEGER(_i, _n, ...) DC_API_MEMBER_(int64_t, __VA_ARGS__);
#define DC_API_MEMBER_DECIMAL(_i, _n, ...) DC_API_MEMBER_(double, __VA_ARGS__);
#define DC_API_MEMBER_YES_NO(_i, _n, ...)  DC_API_MEMBER_(bool, __VA_ARGS__);
#define DC_API_MEMBER_TEXT(_i, _n, ...)                                                            \
	DC_API_MEMBER_(char, __VA_ARGS__)[DC_API_NUMBER(DC_API_A4(__VA_ARGS__)) + 1];
#define DC_API_MEMBER_CHOICE(_i, _n, ...)                                                          \
	DC_API_HAS(DC_API_A2(__VA_ARGS__), DC_API_ID(DC_API_A1(__VA_ARGS__)))                      \
	enum {                                                                                     \
		DC_API_EACH(DC_API_ENUM_,                                                          \
			    DC_API_PREFIX(_n, DC_API_ID(DC_API_A1(__VA_ARGS__))),                  \
			    DC_API_FROM3(__VA_ARGS__))                                             \
	} DC_API_ID(DC_API_A1(__VA_ARGS__));
#define DC_API_MEMBER_UNKNOWN(_i, _n, ...) char without_type_##_i;

#define DC_API_PREFIX(_n, _id)  DC_API_PREFIX_(_n, _id)
#define DC_API_PREFIX_(_n, _id) _n##_##_id##_
/* DC_API_FROM3 leaves one empty argument at the end. */
#define DC_API_EACH(_f, _p, ...)  DC_API_EACH_(_f, _p, __VA_ARGS__)
#define DC_API_EACH_(_f, _p, ...) DC_API_CAT4(_f, NUM_VA_ARGS_LESS_1(__VA_ARGS__))(_p, __VA_ARGS__)

/* Checks of the compiler. scripts/description.py checks the characters after the link. */
#define DC_API_SAFE_MAX 9007199254740991LL
#define DC_API_DECIMAL_MAX 999999999999999LL
#define DC_API_CHECK_(_i, _n, _name, _req)                                                         \
	BUILD_ASSERT(DC_API_GIVEN(_name),                                                          \
		     #_n ": field number " #_i " (from 0): the name is missing");                  \
	BUILD_ASSERT(sizeof(STRINGIFY(_name)) <= 32,                                               \
		     #_n ": a field name has more than 31 characters: " STRINGIFY(_name));         \
	BUILD_ASSERT(DC_API_REQ(_req) != 2,                                                        \
		     #_n ": write REQUIRED or OPTIONAL after the name of " STRINGIFY(_name));
#define DC_API_CHECK_RANGE(_n, _name, _least, _largest, _form)                                     \
	BUILD_ASSERT(DC_API_GIVEN(_least) && DC_API_GIVEN(_largest),                               \
		     #_n ": the permitted range is missing: " STRINGIFY(_name) ". Write " _form);  \
	BUILD_ASSERT(DC_API_NUMBER(_least) <= DC_API_NUMBER(_largest),                             \
		     #_n ": the least value is above the largest one: " STRINGIFY(_name));
#define DC_API_CHECK_UNIT(_n, _name, _unit, _more)                                                 \
	BUILD_ASSERT(sizeof("" _unit) <= 16,                                                       \
		     #_n ": a unit has more than 15 bytes: " STRINGIFY(_name));                    \
	DC_API_CHECK_END(_n, _name, _more)
#define DC_API_CHECK_END(_n, _name, _more)                                                         \
	BUILD_ASSERT(!DC_API_GIVEN(_more), #_n ": too many values for the field " STRINGIFY(_name));

#define DC_API_CHECK_INTEGER(_i, _n, ...)                                                          \
	DC_API_CHECK_(_i, _n, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__))                      \
	DC_API_CHECK_RANGE(_n, DC_API_A1(__VA_ARGS__), DC_API_A3(__VA_ARGS__),                     \
			   DC_API_A4(__VA_ARGS__),                                                 \
			   "INTEGER(name, REQUIRED or OPTIONAL, least, largest, unit)")            \
	BUILD_ASSERT(DC_API_NUMBER(DC_API_A3(__VA_ARGS__)) >= -DC_API_SAFE_MAX &&                  \
			     DC_API_NUMBER(DC_API_A4(__VA_ARGS__)) <= DC_API_SAFE_MAX,             \
		     #_n ": an integer has at most 53 bits. Send a longer number as a TEXT");      \
	DC_API_CHECK_UNIT(_n, DC_API_A1(__VA_ARGS__), DC_API_A5(__VA_ARGS__),                      \
			  DC_API_A6(__VA_ARGS__))
#define DC_API_CHECK_DECIMAL(_i, _n, ...)                                                          \
	DC_API_CHECK_(_i, _n, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__))                      \
	DC_API_CHECK_RANGE(_n, DC_API_A1(__VA_ARGS__), DC_API_A4(__VA_ARGS__),                     \
			   DC_API_A5(__VA_ARGS__),                                                 \
			   "DECIMAL(name, REQUIRED or OPTIONAL, places, least, largest, unit)")    \
	BUILD_ASSERT(DC_API_NUMBER(DC_API_A3(__VA_ARGS__)) >= 1 &&                                 \
			     DC_API_NUMBER(DC_API_A3(__VA_ARGS__)) <= 6,                           \
		     #_n ": a DECIMAL has 1 to 6 decimal places: " STRINGIFY(                      \
			     DC_API_A1(__VA_ARGS__)));                                             \
	BUILD_ASSERT(DC_API_SCALED(DC_API_A3(__VA_ARGS__), DC_API_A4(__VA_ARGS__)) >=              \
				     -DC_API_DECIMAL_MAX &&                                        \
			     DC_API_SCALED(DC_API_A3(__VA_ARGS__), DC_API_A5(__VA_ARGS__)) <=      \
				     DC_API_DECIMAL_MAX,                                           \
		     #_n ": a DECIMAL has at most 15 digits: " STRINGIFY(DC_API_A1(__VA_ARGS__))); \
	DC_API_CHECK_UNIT(_n, DC_API_A1(__VA_ARGS__), DC_API_A6(__VA_ARGS__),                      \
			  DC_API_A7(__VA_ARGS__))
#define DC_API_CHECK_YES_NO(_i, _n, ...)                                                           \
	DC_API_CHECK_(_i, _n, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__))                      \
	DC_API_CHECK_END(_n, DC_API_A1(__VA_ARGS__), DC_API_A3(__VA_ARGS__))
#define DC_API_CHECK_TEXT(_i, _n, ...)                                                             \
	DC_API_CHECK_(_i, _n, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__))                      \
	DC_API_CHECK_RANGE(_n, DC_API_A1(__VA_ARGS__), DC_API_A3(__VA_ARGS__),                     \
			   DC_API_A4(__VA_ARGS__),                                                 \
			   "TEXT(name, REQUIRED or OPTIONAL, least length, largest length)")       \
	BUILD_ASSERT(DC_API_NUMBER(DC_API_A3(__VA_ARGS__)) >= 0 &&                                 \
			     DC_API_NUMBER(DC_API_A4(__VA_ARGS__)) >= 1 &&                         \
			     DC_API_NUMBER(DC_API_A4(__VA_ARGS__)) <= 900,                         \
		     #_n ": a TEXT has 1 to 900 bytes: " STRINGIFY(DC_API_A1(__VA_ARGS__)));       \
	DC_API_CHECK_END(_n, DC_API_A1(__VA_ARGS__), DC_API_A5(__VA_ARGS__))
#define DC_API_CHECK_CHOICE(_i, _n, ...)                                                           \
	DC_API_CHECK_(_i, _n, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__))                      \
	BUILD_ASSERT(DC_API_GIVEN(DC_API_A3(__VA_ARGS__)),                                         \
		     #_n ": the permitted names are missing: " STRINGIFY(                          \
			     DC_API_A1(__VA_ARGS__)) ". Write CHOICE(name, REQUIRED or "           \
						     "OPTIONAL, first, second, ...)");             \
	BUILD_ASSERT(sizeof(DC_API_CHOICES(__VA_ARGS__)) <= 440,                                   \
		     #_n ": the names of a CHOICE have more than 439 bytes: " STRINGIFY(           \
			     DC_API_A1(__VA_ARGS__)));
#define DC_API_CHECK_UNKNOWN(_i, _n, ...)                                                          \
	BUILD_ASSERT(0, #_n ": field number " #_i " (from 0): the type is missing or unknown. "    \
			    "Write INTEGER(...), DECIMAL(...), YES_NO(...), TEXT(...) or "         \
			    "CHOICE(...)");

/* "red|green|blue" */
#define DC_API_CHOICES(...) DC_API_EACH(DC_API_NAMES_, _, DC_API_FROM3(__VA_ARGS__))
#define DC_API_LAST(...)    (NUM_VA_ARGS_LESS_1(DC_API_FROM3(__VA_ARGS__)) - 1)

#define DC_API_SCALE(_places)                                                                      \
	(DC_API_NUMBER(_places) == 1   ? 10                                                        \
	 : DC_API_NUMBER(_places) == 2 ? 100                                                       \
	 : DC_API_NUMBER(_places) == 3 ? 1000                                                      \
	 : DC_API_NUMBER(_places) == 4 ? 10000                                                     \
	 : DC_API_NUMBER(_places) == 5 ? 100000                                                    \
				       : 1000000)
#define DC_API_SCALED(_places, _x) DC_DESC_SCALED(DC_API_NUMBER(_x), DC_API_SCALE(_places))

/* The record of a field in the section. */
#define DC_API_RECORD_(_i, _type, _name, _req, ...)                                                \
	{.key = (_i) + 1,                                                                          \
	 .type = DC_DESC_##_type,                                                                  \
	 .required = DC_API_REQ(_req) == 1,                                                        \
	 .name = STRINGIFY(_name),                                                                 \
	 __VA_ARGS__},
#define DC_API_RECORD_INTEGER(_i, _n, ...)                                                         \
	DC_API_RECORD_(_i, INTEGER, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__),                \
		       .least = DC_API_NUMBER(DC_API_A3(__VA_ARGS__)),                             \
		       .largest = DC_API_NUMBER(DC_API_A4(__VA_ARGS__)),                           \
		       .unit = "" DC_API_A5(__VA_ARGS__))
#define DC_API_RECORD_DECIMAL(_i, _n, ...)                                                         \
	DC_API_RECORD_(_i, DECIMAL, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__),                \
		       .decimals = DC_API_NUMBER(DC_API_A3(__VA_ARGS__)),                          \
		       .least = DC_API_SCALED(DC_API_A3(__VA_ARGS__), DC_API_A4(__VA_ARGS__)),     \
		       .largest = DC_API_SCALED(DC_API_A3(__VA_ARGS__), DC_API_A5(__VA_ARGS__)),   \
		       .unit = "" DC_API_A6(__VA_ARGS__))
#define DC_API_RECORD_YES_NO(_i, _n, ...)                                                          \
	DC_API_RECORD_(_i, YES_NO, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__), .least = 0)
#define DC_API_RECORD_TEXT(_i, _n, ...)                                                            \
	DC_API_RECORD_(_i, TEXT, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__),                   \
		       .least = DC_API_NUMBER(DC_API_A3(__VA_ARGS__)),                             \
		       .largest = DC_API_NUMBER(DC_API_A4(__VA_ARGS__)))
#define DC_API_RECORD_CHOICE(_i, _n, ...)                                                          \
	DC_API_RECORD_(_i, CHOICE, DC_API_A1(__VA_ARGS__), DC_API_A2(__VA_ARGS__),                 \
		       .choices = DC_API_CHOICES(__VA_ARGS__))
#define DC_API_RECORD_UNKNOWN(_i, _n, ...) {.key = 0},

/* The same for the check in the device. */
#define DC_API_TABLE_(_n, _type, _name, _req, ...)                                                 \
	{.type = DC_DESC_##_type,                                                                  \
	 .offset = offsetof(struct _n, _name),                                                     \
	 .has = DC_API_HAS_AT(_n, _req, _name),                                                    \
	 .size = MIN(sizeof(((struct _n *)0)->_name), UINT8_MAX),                                  \
	 __VA_ARGS__},
#define DC_API_TABLE_INTEGER(_i, _n, ...)                                                          \
	DC_API_TABLE_(_n, INTEGER, DC_API_ID(DC_API_A1(__VA_ARGS__)), DC_API_A2(__VA_ARGS__),      \
		      .least = DC_API_NUMBER(DC_API_A3(__VA_ARGS__)),                              \
		      .largest = DC_API_NUMBER(DC_API_A4(__VA_ARGS__)))
#define DC_API_TABLE_DECIMAL(_i, _n, ...)                                                          \
	DC_API_TABLE_(_n, DECIMAL, DC_API_ID(DC_API_A1(__VA_ARGS__)), DC_API_A2(__VA_ARGS__),      \
		      .decimals = DC_API_NUMBER(DC_API_A3(__VA_ARGS__)),                           \
		      .least = DC_API_SCALED(DC_API_A3(__VA_ARGS__), DC_API_A4(__VA_ARGS__)),      \
		      .largest = DC_API_SCALED(DC_API_A3(__VA_ARGS__), DC_API_A5(__VA_ARGS__)))
#define DC_API_TABLE_YES_NO(_i, _n, ...)                                                           \
	DC_API_TABLE_(_n, YES_NO, DC_API_ID(DC_API_A1(__VA_ARGS__)), DC_API_A2(__VA_ARGS__),       \
		      .least = 0)
#define DC_API_TABLE_TEXT(_i, _n, ...)                                                             \
	DC_API_TABLE_(_n, TEXT, DC_API_ID(DC_API_A1(__VA_ARGS__)), DC_API_A2(__VA_ARGS__),         \
		      .least = DC_API_NUMBER(DC_API_A3(__VA_ARGS__)),                              \
		      .largest = DC_API_NUMBER(DC_API_A4(__VA_ARGS__)))
#define DC_API_TABLE_CHOICE(_i, _n, ...)                                                           \
	DC_API_TABLE_(_n, CHOICE, DC_API_ID(DC_API_A1(__VA_ARGS__)), DC_API_A2(__VA_ARGS__),       \
		      .largest = DC_API_LAST(__VA_ARGS__))
#define DC_API_TABLE_UNKNOWN(_i, _n, ...) {.type = 0},

#define DC_API_ONE_INTEGER(_i, _n, ...) +1
#define DC_API_ONE_DECIMAL(_i, _n, ...) +1
#define DC_API_ONE_YES_NO(_i, _n, ...)  +1
#define DC_API_ONE_TEXT(_i, _n, ...)    +1
#define DC_API_ONE_CHOICE(_i, _n, ...)  +1
#define DC_API_ONE_UNKNOWN(_i, _n, ...) +1

/* Bytes of the largest value with its key. A key is at most 16 and has one byte. */
#define DC_API_HEAD(_v)                                                                            \
	((_v) <= 23 ? 1 : (_v) <= 255 ? 2 : (_v) <= 65535 ? 3 : (_v) <= 4294967295LL ? 5 : 9)
#define DC_API_SIGNED(_v)        DC_API_HEAD((_v) < 0 ? -1 - (_v) : (_v))
#define DC_API_LARGER(_a, _b)    (DC_API_SIGNED(_a) > DC_API_SIGNED(_b) ? DC_API_SIGNED(_a) : DC_API_SIGNED(_b))
#define DC_API_BYTES_INTEGER(_i, _n, ...)                                                          \
	+1 + DC_API_LARGER(DC_API_NUMBER(DC_API_A3(__VA_ARGS__)),                                  \
			   DC_API_NUMBER(DC_API_A4(__VA_ARGS__)))
#define DC_API_BYTES_DECIMAL(_i, _n, ...)                                                          \
	+1 + DC_API_LARGER(DC_API_SCALED(DC_API_A3(__VA_ARGS__), DC_API_A4(__VA_ARGS__)),          \
			   DC_API_SCALED(DC_API_A3(__VA_ARGS__), DC_API_A5(__VA_ARGS__)))
#define DC_API_BYTES_YES_NO(_i, _n, ...) +2
#define DC_API_BYTES_TEXT(_i, _n, ...)                                                             \
	+1 + DC_API_HEAD(DC_API_NUMBER(DC_API_A4(__VA_ARGS__))) +                                  \
		DC_API_NUMBER(DC_API_A4(__VA_ARGS__))
#define DC_API_BYTES_CHOICE(_i, _n, ...) +1 + DC_API_HEAD(DC_API_LAST(__VA_ARGS__))
#define DC_API_BYTES_UNKNOWN(_i, _n, ...)

#endif /* DOVECAVE_API_H_ */
