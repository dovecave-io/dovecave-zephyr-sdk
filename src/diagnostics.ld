/* SPDX-License-Identifier: Apache-2.0 */
/* The build ID, as an ELF note in the image. Tools find it in zephyr.elf by the section name. */
SECTION_PROLOGUE(.note.gnu.build-id,,SUBALIGN(4))
{
	dovecave_build_id_note = .;
	KEEP(*(.note.gnu.build-id))
} GROUP_LINK_IN(ROMABLE_REGION)
