/*
 * Contents of calls and messages: CBOR on the radio, a structure in the application. The rules are
 * in docs/api.md. Plain C without Zephyr: tests/api/codec_test.py checks it against the vectors of
 * Dovecave.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef API_CODEC_H_
#define API_CODEC_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <dovecave/api_types.h>

/*
 * Checks a content against the description and writes the values. The structure has
 * entry->values_size bytes. false: the content breaks a rule. The structure then has a part of the
 * values and must not be used.
 */
bool dc_api_decode(const struct dc_api_entry *entry, const uint8_t *data, size_t len, void *values);

/* No place in the buffer. Every other negative value: key of the field with a wrong value. */
#define DC_API_NO_SPACE (-256)

/* Checks the values against the description and writes the content. Returns its length. */
int dc_api_encode(const struct dc_api_entry *entry, const void *values, uint8_t *out, size_t cap);

#endif
