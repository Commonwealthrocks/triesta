/* efi.ld */
/* last updated: 19/11/2026 */
ENTRY(efi_main)
SECTIONS
{
    . = 0x1000;
    .text : ALIGN(4096) {
        *(.text)
        *(.text.*)
    }
    .rdata : ALIGN(4096) {
        *(.rodata)
        *(.rodata.*)
        *(.rdata)
        *(.rdata.*)
    }
    .data : ALIGN(4096) {
        *(.data)
        *(.data.*)
        *(.bss)
        *(.bss.*)
        *(COMMON)
    }
    .reloc : ALIGN(4096) {
        *(.reloc)
    }
    /DISCARD/ : {
        *(.eh_frame)
        *(.comment)
        *(.pdata)
        *(.xdata)
    }
}

/* end */