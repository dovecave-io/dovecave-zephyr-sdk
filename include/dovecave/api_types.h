/*
 * What the device keeps of a description, for the check of its contents. The macros of
 * dovecave/api.h write it. Not an application interface. Plain C without Zephyr.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_API_TYPES_H_
#define DOVECAVE_API_TYPES_H_

#include <stdint.h>

/* The key is the place in the list, from 1. */
struct dc_api_field {
	/* As in struct dc_desc_field. Choice: 0 and the number of the last name. */
	int64_t least;
	int64_t largest;
	/* Place of the value in the structure of the application. */
	uint16_t offset;
	/* Place of has_<name>, DC_API_REQUIRED for a required field. */
	uint16_t has;
	/* DC_DESC_INTEGER and the others of dovecave/description.h. */
	uint8_t type;
	uint8_t decimals;
	/* Bytes of the value in the structure. An enum has 1, 2 or 4. */
	uint8_t size;
};

#define DC_API_REQUIRED UINT16_MAX

struct dc_api_entry {
	const char *address;
	const struct dc_api_field *fields;
	uint16_t values_size;
	uint8_t count;
};

#endif /* DOVECAVE_API_TYPES_H_ */
