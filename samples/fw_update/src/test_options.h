/*
 * Options of the native_sim program for the tests: a new image that fails or hangs.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TEST_OPTIONS_H_
#define TEST_OPTIONS_H_

#include <stdbool.h>

#ifdef CONFIG_ARCH_POSIX
/* -fail_test: the self test of a new image fails. */
extern bool test_fail;
/* -hang_start: blocks for ever, before Bluetooth and the stack start. */
void test_hang(void);
#else
#define test_fail false
static inline void test_hang(void)
{
}
#endif

#endif /* TEST_OPTIONS_H_ */
