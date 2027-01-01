/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The description of the functions and messages (dovecave/api.h). COPY removes the flag ALLOC: the
 * section is in zephyr.elf only, and neither the flash memory nor the RAM of the device has it. The
 * first and the last line restore the address for the sections that follow.
 */
dovecave_api_address = .;
.dovecave_api 0 (COPY) : { KEEP(*(.dovecave_api .dovecave_api.*)) }
. = dovecave_api_address;
