;; trampoline.asm
;; last updated: 16/11/2026
[org 0x0000]
[bits 16]
start:
    jmp short real_start
    nop
    times 8-($-$$) db 0
mb_target_stack:    dq 0
mb_target_cpu_id:   dq 0
mb_entry_fn:        dq 0
mb_ap_ready:        dq 0
mb_pml4:            dq 0
real_start:
    cli
    cld
    mov ax, 0x7000
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x0FE0
    lgdt [gdt32_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp dword 0x18:(0x70000 + pm32)
[bits 32]
pm32:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    mov eax, [0x70028]
    test eax, eax
    jnz .has_pml4
    mov eax, 0x1000
.has_pml4:
    mov cr3, eax
    mov eax, cr4
    or eax, (1 << 5) | (1 << 9) | (1 << 10)
    mov cr4, eax
    mov ecx, 0xC0000080
    rdmsr
    or eax, (1 << 8) | (1 << 11)
    wrmsr
    mov eax, cr0
    or eax, (1 << 31) | (1 << 16) | 1
    mov cr0, eax
    lgdt [0x70000 + gdt64_desc]
    jmp 0x08:(0x70000 + lm64)
[bits 64]
lm64:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov rsp, [0x70008]
    mov rdi, [0x70010]
    mov rcx, [0x70010]
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    mov rax, [0x70018]
    call rax
.ap_halt:
    hlt
    jmp .ap_halt
align 16
gdt_table:
    dq 0x0000000000000000
    dq 0x0020980000000000
    dq 0x0000920000000000
    dq 0x00cf9a000000ffff
    dq 0x00cf92000000ffff
gdt_table_end:
gdt32_desc:
    dw gdt_table_end - gdt_table - 1
    dd 0x70000 + gdt_table
gdt64_desc:
    dw gdt_table_end - gdt_table - 1
    dq 0x70000 + gdt_table

;; end