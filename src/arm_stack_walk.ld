/* SPDX-License-Identifier: Apache-2.0 */
/* The larger unwind tables. The linker script of Zephyr has them only with one of these options. */
#if !defined(CONFIG_CPP) && !defined(CONFIG_RUST) && !defined(CONFIG_ARCH_STACKWALK)
SECTION_PROLOGUE(.ARM.extab,,)
{
	*(.ARM.extab* .gnu.linkonce.armextab.*)
} GROUP_LINK_IN(ROMABLE_REGION)
#endif
