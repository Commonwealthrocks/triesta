/* linker.ld */
/* last updated: 16/11/2026 */
ENTRY(kernel_main)
SECTIONS
{
    . = 0x100000;
    .text : {
        *(.text.entry)
        *(.text)
        *(.text.*)
    }
    .rodata : {
        *(.rodata)
        *(.rodata.*)
        *(.rdata)
        *(.rdata.*)
    }
    .data : {
        *(.data)
        *(.data.*)
    }
    .bss : {
        bss_start = .;
        *(COMMON)
        *(.bss)
        *(.bss.*)
        bss_end = .;
    }
    . = ALIGN(4096);
    kernel_end = .;
    /DISCARD/ : {
        *(.eh_frame)
        *(.comment)
        *(.pdata)
        *(.xdata)
        *(.reloc)
    }
}

/* end */