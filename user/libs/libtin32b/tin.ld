/* tin.ld */
/* last updated: 20/11/2026 */
ENTRY(_start)
PHDRS
{
    text PT_LOAD FILEHDR PHDRS FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    relro PT_GNU_RELRO;
    data PT_LOAD FLAGS(6);
    dyn PT_DYNAMIC;
    note PT_NOTE FLAGS(4);
}
SECTIONS
{
    PROVIDE_HIDDEN(__ehdr_start = 0);
    . = 0x0 + SIZEOF_HEADERS;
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
    .note.gnu.build-id : {
        *(.note.gnu.build-id)
    } :rodata :note
    .hash : { *(.hash) } :rodata
    .gnu.hash : { *(.gnu.hash) } :rodata
    .dynsym : { *(.dynsym) } :rodata
    .dynstr : { *(.dynstr) } :rodata
    .rela.dyn : { *(.rela.dyn) *(.rela.*) } :rodata
    . = ALIGN(0x1000);
    .data.rel.ro : {
        *(.data.rel.ro .data.rel.ro.*)
    } :data :relro
    .init_array : {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array))
        PROVIDE_HIDDEN(__preinit_array_end = .);
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) .init_array))
        PROVIDE_HIDDEN(__init_array_end = .);
    } :data :relro
    .fini_array : {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) .fini_array))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } :data :relro
    .dynamic : { *(.dynamic) } :data :dyn :relro
    .got : { *(.got .got.plt) } :data :relro
    . = ALIGN(0x1000);
    .data : {
        *(.data .data.*)
    } :data
    .bss : {
        *(.bss .bss.* COMMON)
    } :data
    /DISCARD/ : {
        *(.eh_frame)
        *(.comment)
        *(.interp)
    }
}

/* end */