/* linker_dyn.ld */
/* last updated: 20/11/2026 */
ENTRY(_start)
SECTIONS
{
    . = 0x400000000 + SIZEOF_HEADERS;

    .interp : { *(.interp) }
    .note.gnu.build-id : { *(.note.gnu.build-id) }
    .note.triesta.profile : { KEEP(*(.note.triesta.profile)) }
    .hash : { *(.hash) }
    .gnu.hash : { *(.gnu.hash) }
    .dynsym : { *(.dynsym) }
    .dynstr : { *(.dynstr) }
    .rela.dyn : { *(.rela.dyn) }
    .rela.plt : { *(.rela.plt) }
    . = ALIGN(0x1000);
    .plt : { *(.plt) *(.plt.got) *(.plt.sec) }
    .text : {
        *(.text.entry)
        *(.text)
        *(.text.*)
    }
    . = ALIGN(0x1000);
    .rodata : {
        *(.rodata)
        *(.rodata.*)
    }
    .eh_frame_hdr : { *(.eh_frame_hdr) }
    .eh_frame : { KEEP (*(.eh_frame)) }
    . = ALIGN(0x1000);
    .init_array : {
        PROVIDE_HIDDEN (__init_array_start = .);
        KEEP (*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
        KEEP (*(.init_array EXCLUDE_FILE (*crtend.o *crtend?.o) .ctors))
        PROVIDE_HIDDEN (__init_array_end = .);
    }
    .fini_array : {
        PROVIDE_HIDDEN (__fini_array_start = .);
        KEEP (*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))
        KEEP (*(.fini_array EXCLUDE_FILE (*crtend.o *crtend?.o) .dtors))
        PROVIDE_HIDDEN (__fini_array_end = .);
    }
    .dynamic : { *(.dynamic) }
    .got : { *(.got) }
    .got.plt : { *(.got.plt) }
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
        *(.data.*)
    }
    .bss : {
        *(.bss)
        *(.bss.*)
        *(COMMON)
    }
}

/* end */