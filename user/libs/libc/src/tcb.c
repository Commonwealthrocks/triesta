// tcb.c
// last updated: 28/11/2026
#include "tcb.h"
#include <elf.h>
#include <stdint.h>
#include <string.h>
#include <sys/syscall.h>
#include <triesta_types.h>
static struct __triesta_tcb main_tcb__;
static u64 main_fs_box__[8];
usize __stack_chk_guard = 0x595E9FB7A3D14200ULL;
__attribute__((noreturn, no_stack_protector)) void __stack_chk_fail(void)
{
    syscall1(SYS_EXIT, 127);
    for (;;)
    {
    }
}
static volatile int tls_ready__ = 0;
static u64 tls_img_vaddr__ = 0;
static usize tls_filesz__ = 0;
static usize tls_memsz__ = 0;
static usize tls_align__ = 16;
__attribute__((no_stack_protector)) void __libc_set_tls_box(u64 *box, struct __triesta_tcb *tcb)
{
    box[0] = (u64)box;
    box[1] = (u64)tcb;
    box[5] = (u64)__stack_chk_guard;
}
struct __triesta_tcb *__libc_cur_tcb(void)
{
    if (!__atomic_load_n(&tls_ready__, __ATOMIC_ACQUIRE))
        return &main_tcb__;
    struct __triesta_tcb *tcb = 0;
    __asm__ __volatile__("mov %%fs:8, %0" : "=r"(tcb));
    if (!tcb)
        return &main_tcb__;
    return tcb;
}
__attribute__((no_stack_protector)) void __libc_init_main_tcb(const void *phdrs, u16 phnum)
{
    usize canary = 0;
    if (syscall3(SYS_GETRANDOM, (i64)(uintptr_t)&canary, (i64)sizeof(canary), 0) == (i64)sizeof(canary))
    {
        canary &= ~0xFFULL;
        if (canary != 0)
            __stack_chk_guard = canary;
    }
    const Elf64_Phdr *ph = (const Elf64_Phdr *)phdrs;
    if (ph && phnum > 0)
    {
        for (u16 i = 0; i < phnum; i++)
        {
            if (ph[i].p_type == PT_TLS && ph[i].p_memsz > 0)
            {
                tls_img_vaddr__ = ph[i].p_vaddr;
                tls_filesz__ = ph[i].p_filesz;
                tls_memsz__ = ph[i].p_memsz;
                tls_align__ = ph[i].p_align ? ph[i].p_align : 16;
                break;
            }
        }
    }
    main_tcb__.tid_ = (int)syscall0(SYS_GETTID);
    i64 existing_fs = syscall1(SYS_SET_TLS, (i64)-1);
    if (existing_fs > 0)
    {
        u64 *tcb_hdr = (u64 *)(uintptr_t)existing_fs;
        tcb_hdr[0] = (u64)(uintptr_t)existing_fs;
        tcb_hdr[1] = (u64)(uintptr_t)&main_tcb__;
        tcb_hdr[5] = (u64)__stack_chk_guard;
    }
    else
    {
        __libc_set_tls_box(main_fs_box__, &main_tcb__);
        syscall1(SYS_SET_TLS, (i64)(uintptr_t)main_fs_box__);
    }
    __atomic_store_n(&tls_ready__, 1, __ATOMIC_RELEASE);
}
usize __libc_pt_tls_info(u64 *out_img_addr, usize *out_filesz, usize *out_memsz, usize *out_align)
{
    if (out_img_addr)
        *out_img_addr = tls_img_vaddr__;
    if (out_filesz)
        *out_filesz = tls_filesz__;
    if (out_memsz)
        *out_memsz = tls_memsz__;
    if (out_align)
        *out_align = tls_align__;
    return tls_memsz__;
}

// end