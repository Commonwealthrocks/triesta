;; isr.asm
;; last updated: 23/12/2026
[bits 64]
section .text
global isr32
global isr253
global isr33
extern kbd__irq
extern sched__tick
extern sched__ipi
extern sched__finish
%macro SCHED_ISR 2
%1:
    test byte [rsp + 8], 3
    jz %%kernel_entry
    swapgs
%%kernel_entry:
    cld
    pushfq
    and qword [rsp], ~0x40400
    popfq
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rcx, rsp
    mov rdi, rsp
    mov rbp, rsp
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    call %2
    mov rsp, rax
    mov rbx, rsp
    mov rcx, rbx
    mov rdi, rbx
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    call sched__finish
    mov rsp, rbx
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    cli
    test byte [rsp + 8], 3
    jz %%skip_swapgs
    swapgs
%%skip_swapgs:
    iretq
%endmacro
SCHED_ISR isr32, sched__tick
SCHED_ISR isr253, sched__ipi
isr33:
    test byte [rsp + 8], 3
    jz .isr33_kernel
    swapgs
.isr33_kernel:
    cld
    pushfq
    and qword [rsp], ~0x40400
    popfq
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rbp, rsp
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    call kbd__irq
    mov rsp, rbp
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    test byte [rsp + 8], 3
    jz .isr33_skip_swapgs
    swapgs
.isr33_skip_swapgs:
    iretq
global isr36
extern serial__irq4
isr36:
    test byte [rsp + 8], 3
    jz .isr36_kernel
    swapgs
.isr36_kernel:
    cld
    pushfq
    and qword [rsp], ~0x40400
    popfq
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rbp, rsp
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    call serial__irq4
    mov rsp, rbp
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    test byte [rsp + 8], 3
    jz .isr36_skip_swapgs
    swapgs
.isr36_skip_swapgs:
    iretq
%macro ISR_NOERRCODE 1
  global isr%1
  isr%1:
    push 0
    push %1
    jmp isr_common_stub
%endmacro
%macro ISR_ERRCODE 1
  global isr%1
  isr%1:
    push %1
    jmp isr_common_stub
%endmacro
%macro ISR_PARANOID_NOERRCODE 1
  global isr%1
  isr%1:
    push 0
    push %1
    jmp isr_paranoid_stub
%endmacro
%macro ISR_PARANOID_ERRCODE 1
  global isr%1
  isr%1:
    push %1
    jmp isr_paranoid_stub
%endmacro
ISR_NOERRCODE 0
ISR_PARANOID_NOERRCODE 1
ISR_PARANOID_NOERRCODE 2
ISR_NOERRCODE 3
ISR_NOERRCODE 4
ISR_NOERRCODE 5
ISR_NOERRCODE 6
ISR_NOERRCODE 7
ISR_PARANOID_ERRCODE 8
ISR_NOERRCODE 9
ISR_ERRCODE   10
ISR_ERRCODE   11
ISR_ERRCODE   12
ISR_ERRCODE   13
ISR_ERRCODE   14
ISR_NOERRCODE 15
ISR_NOERRCODE 16
ISR_ERRCODE   17
ISR_PARANOID_NOERRCODE 18
ISR_NOERRCODE 19
ISR_NOERRCODE 20
ISR_ERRCODE   21
ISR_NOERRCODE 22
ISR_NOERRCODE 23
ISR_NOERRCODE 24
ISR_NOERRCODE 25
ISR_NOERRCODE 26
ISR_NOERRCODE 27
ISR_NOERRCODE 28
ISR_ERRCODE   29
ISR_ERRCODE   30
ISR_NOERRCODE 31
extern exception_handler
isr_common_stub:
    test byte [rsp + 24], 3
    jz .isr_common_kernel
    swapgs
.isr_common_kernel:
    cld
    pushfq
    and qword [rsp], ~0x40400
    popfq
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rcx, rsp
    mov rdi, rsp
    mov rbp, rsp
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    call exception_handler
    mov rsp, rbp
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16
    cli
    test byte [rsp + 8], 3
    jz .isr_common_skip_swapgs
    swapgs
.isr_common_skip_swapgs:
    iretq
isr_paranoid_stub:
    cld
    pushfq
    and qword [rsp], ~0x40400
    popfq
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rbp, rsp
    xor ebx, ebx
    mov ecx, 0xC0000101
    rdmsr
    shl rdx, 32
    or rax, rdx
    test rax, rax
    jz .paranoid_do_swapgs
    mov rcx, 0x400000000
    cmp rax, rcx
    jb .paranoid_gs_ok
.paranoid_do_swapgs:
    swapgs
    mov ebx, 1
.paranoid_gs_ok:
    mov rcx, rbp
    mov rdi, rbp
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    call exception_handler
    mov rsp, rbp
    test ebx, ebx
    jz .paranoid_no_exit_swapgs
    swapgs
.paranoid_no_exit_swapgs:
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16
    iretq
global isr254
extern smp__tlb_ack
isr254:
    test byte [rsp + 8], 3
    jz .isr254_kernel
    swapgs
.isr254_kernel:
    cld
    pushfq
    and qword [rsp], ~0x40400
    popfq
    push rax
    push rcx
    push rdx
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push rbp
    mov rbp, rsp
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    call smp__tlb_ack
    mov rsp, rbp
    pop rbp
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rax
    test byte [rsp + 8], 3
    jz .isr254_skip_swapgs
    swapgs
.isr254_skip_swapgs:
    iretq
global isr_spurious
isr_spurious:
    iretq
extern irq__dispatch
%macro IRQ_DEV 1
  global isr%1
  isr%1:
    test byte [rsp + 8], 3
    jz %%kern
    swapgs
%%kern:
    cld
    pushfq
    and qword [rsp], ~0x40400
    popfq
    push rax
    push rcx
    push rdx
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push rbp
    mov rbp, rsp
    mov rdi, %1
    mov rcx, %1
    and rsp, 0xFFFFFFFFFFFFFFF0
    sub rsp, 32
    call irq__dispatch
    mov rsp, rbp
    pop rbp
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rax
    test byte [rsp + 8], 3
    jz %%skip_swap
    swapgs
%%skip_swap:
    iretq
%endmacro
%assign vec 48
%rep 192
  IRQ_DEV vec
%assign vec vec+1
%endrep
section .rodata
align 8
global irq_stub_table
irq_stub_table:
%assign vec 48
%rep 192
  dq isr%+vec
%assign vec vec+1
%endrep
section .text
global syscall_entry
global user_rsp_scratch
extern syscall__dispatch
extern cur_kern_stack__
extern syscall__check_sigs
extern syscall__take_sigret
section .data
align 8
user_rsp_scratch: dq 0
section .text
syscall_entry:
    swapgs
    cld
    mov [gs:0x18], rsp
    mov rsp, [gs:0x10]
    push qword [gs:0x18]
    push r11
    push rcx
    push rax
    push rbx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r12
    push r13
    push r14
    push r15
    mov r12, rax
    mov r13, rdi
    mov r14, rsi
    mov r15, rdx
    mov rdi, r12
    mov rsi, r13
    mov rdx, r14
    mov rcx, r15
    mov r8,  r10
    mov rbx, rsp
    sub rsp, 48
    mov [rsp + 32], r10
    mov r9, rbx
    call syscall__dispatch
    mov rsp, rbx
    mov [rbx + 96], rax
    sub rsp, 48
    mov rdi, rbx
    mov rcx, rbx
    call syscall__check_sigs
    cli
    mov rsp, rbx
    sub rsp, 64
    mov rdi, rbx
    mov rcx, rbx
    call syscall__take_sigret
    test eax, eax
    jnz .sigret_iretq
    mov rsp, rbx
    pop r15
    pop r14
    pop r13
    pop r12
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rbx
    pop rax
    pop rcx
    pop r11
    and r11, ~0x77500
    or r11, 0x202
    push rax
    mov rax, rcx
    shr rax, 39
    test rax, rax
    jnz .sysret_bad_rip
    mov rax, [rsp + 8]
    shr rax, 39
    test rax, rax
    jnz .sysret_bad_rsp
    pop rax
    cli
    pop rsp
    swapgs
    o64 sysret
.sysret_bad_rip:
    xor ecx, ecx
    jmp .sysret_iretq_fallback
.sysret_bad_rsp:
    mov qword [rsp + 8], 0
    xor ecx, ecx
.sysret_iretq_fallback:
    pop rax
    cli
    pop qword [gs:0x18]
    push qword 0x23
    push qword [gs:0x18]
    push r11
    push qword 0x2B
    push rcx
    swapgs
    iretq
.sigret_iretq:
    cli
    lea rsp, [rbx - 32]
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    swapgs
    iretq

;; end