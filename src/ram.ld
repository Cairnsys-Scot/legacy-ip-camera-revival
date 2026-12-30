ENTRY(_start)
SECTIONS
{
    . = 0;
    .text :
    {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(16);
    }
    .data :
    {
        _data = .;
        LONG(0)
        *(.data .data.*)
        . = ALIGN(16);
    }
    .bss (NOLOAD) :
    {
        _bss = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(16);
        _end = .;
    }
    /DISCARD/ :
    {
        *(.comment .note* .ARM.exidx* .ARM.extab*)
    }
}
