/* linker.ld */
/* last updated: 20/11/2026 */
ENTRY(_start)
PHDRS
{
    text PT_LOAD FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    data PT_LOAD FLAGS(6);
    note PT_NOTE FLAGS(4);
}
SECTIONS
{
    . = 0x400000000;
    .text : {
        *(.text.entry)
        *(.text .text.*)
    } :text
    . = ALIGN(0x1000);
    .rodata : {
        *(.rodata .rodata.*)
    } :rodata
    .note.triesta.profile : {
        KEEP(*(.note.triesta.profile))
    } :rodata :note
    . = ALIGN(0x1000);
    .tdata : {
        *(.tdata .tdata.*)
    } :data
    .tbss : {
        *(.tbss .tbss.* .tcommon)
    } :data
    .data : {
        *(.data .data.*)
    } :data
    .bss : {
        *(.bss .bss.* COMMON)
    } :data
    /DISCARD/ : {
        *(.eh_frame)
        *(.comment)
        *(.pdata)
        *(.xdata)
        *(.reloc)
    }
}

/* end */