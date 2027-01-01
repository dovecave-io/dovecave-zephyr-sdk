/*
 * Layout of the records in the section `.dovecave_api` of a firmware file (ELF). A copy of
 * docs/vectors/description/dovecave_description.h of Dovecave. docs/device-description.md there,
 * section 4, is the text. An application uses dovecave/api.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_DESCRIPTION_H_
#define DOVECAVE_DESCRIPTION_H_

#include <stddef.h>
#include <stdint.h>

#define DC_DESC_SECTION ".dovecave_api"

#define DC_DESC_KIND_VERSION 1
#define DC_DESC_KIND_ENTRY   2

#define DC_DESC_FUNCTION 1 /* a program calls the device */
#define DC_DESC_MESSAGE  2 /* the device sends */

/* The codes of CoAP. */
#define DC_DESC_GET  1
#define DC_DESC_POST 2
#define DC_DESC_PUT  3

#define DC_DESC_INTEGER 1
#define DC_DESC_DECIMAL 2
#define DC_DESC_YES_NO  3
#define DC_DESC_TEXT    4
#define DC_DESC_CHOICE  5

#define DC_DESC_FIELDS_MAX 16

struct dc_desc_head {
	uint8_t magic[4]; /* 'D' 'C' 'A' '1' */
	uint16_t size;    /* of the complete record in bytes */
	uint8_t kind;
	uint8_t fields; /* number of fields, 0 for the version */
};

/* Exactly one in a firmware. */
struct dc_desc_version {
	struct dc_desc_head head;
	uint16_t main_version;
	uint8_t zero[6];
};

struct dc_desc_field {
	uint8_t key;
	uint8_t type;
	uint8_t required; /* 1 or 0 */
	uint8_t decimals; /* 1 to 6 for DC_DESC_DECIMAL, 0 for all others */
	uint8_t zero[4];
	int64_t least;   /* number, scaled number or bytes of a text. 0 for yes/no and choice */
	int64_t largest;
	char name[32];
	char unit[16];
	char choices[440]; /* "red|green|blue" */
};

/* `fields` of the head says how many fields follow. */
struct dc_desc_entry {
	struct dc_desc_head head;
	uint8_t direction;
	uint8_t method;
	uint8_t zero[6];
	char address[64]; /* without the first '/' */
	char title[64];
	char description[512];
};

_Static_assert(sizeof(struct dc_desc_head) == 8, "layout");
_Static_assert(sizeof(struct dc_desc_version) == 16, "layout");
_Static_assert(sizeof(struct dc_desc_entry) == 656, "layout");
_Static_assert(sizeof(struct dc_desc_field) == 512, "layout");
_Static_assert(offsetof(struct dc_desc_entry, address) == 16, "layout");
_Static_assert(offsetof(struct dc_desc_entry, title) == 80, "layout");
_Static_assert(offsetof(struct dc_desc_entry, description) == 144, "layout");
_Static_assert(offsetof(struct dc_desc_field, least) == 8, "layout");
_Static_assert(offsetof(struct dc_desc_field, name) == 24, "layout");
_Static_assert(offsetof(struct dc_desc_field, unit) == 56, "layout");
_Static_assert(offsetof(struct dc_desc_field, choices) == 72, "layout");

/* A decimal number as a scaled integer, for a constant: DC_DESC_SCALED(-40.5, 100) is -4050. */
#define DC_DESC_SCALED(_value, _scale)                                                             \
	((int64_t)((double)(_value) * (_scale) + ((_value) < 0 ? -0.5 : 0.5)))

#endif /* DOVECAVE_DESCRIPTION_H_ */
