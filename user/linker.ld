/* linker.ld */
/* last updated: 17/11/2026 */
ENTRY(_start)
SECTIONS
{
    . = 0x400000000;
    .text : {
        *(.text.entry)
        *(.text)
    }
    .rodata : {
        *(.rodata)
    }
    .tdata : {
        *(.tdata)
        *(.tdata.*)
    }
    .tbss : {
        *(.tbss)
        *(.tbss.*)
        *(.tcommon)
    }
    .data : {
        *(.data)
    }
    .bss : {
        *(.bss)
    }
    /DISCARD/ : {
        *(.eh_frame)
        *(.comment)
        *(.pdata)
        *(.xdata)
        *(.reloc)
    }
}

/* end */