SECTIONS
{
	. = 0x1000;
	.note.gnu.build-id : { KEEP(*(.note.gnu.build-id)) }
	. = 0x1040;
	.text : { *(.text*) }
	/DISCARD/ : { *(.comment) *(.ARM.exidx*) *(.ARM.extab*) }
	. = 0x20000000;
	.bss (NOLOAD) : { *(.bss*) }
}
