// tin_crt0.c
// last updated: 20/11/2026
#include <sys/syscall.h>
#include <triesta/proc.h>
#include <triesta/raw.h>
#include <triesta/sandbox.h>
struct elf64_ehdr_u
{
    u8 e_ident_[16];
    u16 e_type_;
    u16 e_machine_;
    u32 e_version_;
    u64 e_entry_;
    u64 e_phoff_;
    u64 e_shoff_;
    u32 e_flags_;
    u16 e_ehsize_;
    u16 e_phentsize_;
    u16 e_phnum_;
    u16 e_shentsize_;
    u16 e_shnum_;
    u16 e_shstrndx_;
};
struct elf64_phdr_u
{
    u32 p_type_;
    u32 p_flags_;
    u64 p_offset_;
    u64 p_vaddr_;
    u64 p_paddr_;
    u64 p_filesz_;
    u64 p_memsz_;
    u64 p_align_;
};
struct elf64_dyn_u
{
    i64 d_tag_;
    u64 d_val_;
};
struct elf64_rela_u
{
    u64 r_offset_;
    u64 r_info_;
    i64 r_addend_;
};
extern int main(int argc, char **argv, char **envp);
__attribute__((weak)) extern void (*__preinit_array_start[])(void);
__attribute__((weak)) extern void (*__preinit_array_end[])(void);
__attribute__((weak)) extern void (*__init_array_start[])(void);
__attribute__((weak)) extern void (*__init_array_end[])(void);
__attribute__((weak)) extern void (*__fini_array_start[])(void);
__attribute__((weak)) extern void (*__fini_array_end[])(void);
usize __stack_chk_guard = 0x595E9FB7A3D14200ULL;
static u64 tin_tcb__[8] __attribute__((aligned(16)));
void __stack_chk_fail(void)
{
    tin_proc_exit(127);
}
static void apply_pie_relocs(const struct elf64_ehdr_u *ehdr)
{
    if (!ehdr || ehdr->e_type_ != 3U)
        return;
    u64 base = (u64)(usize)ehdr;
    const u8 *pbytes = (const u8 *)ehdr + ehdr->e_phoff_;
    const struct elf64_dyn_u *dyn = (const struct elf64_dyn_u *)0;
    for (u16 i = 0; i < ehdr->e_phnum_; i++)
    {
        const struct elf64_phdr_u *ph = (const struct elf64_phdr_u *)(pbytes + (usize)i * ehdr->e_phentsize_);
        if (ph->p_type_ == 2U)
        {
            dyn = (const struct elf64_dyn_u *)(base + ph->p_vaddr_);
            break;
        }
    }
    if (!dyn)
        return;
    u64 rela_off = 0;
    u64 rela_sz = 0;
    u64 rela_ent = sizeof(struct elf64_rela_u);
    for (const struct elf64_dyn_u *d = dyn; d->d_tag_ != 0; d++)
    {
        if (d->d_tag_ == 7)
            rela_off = d->d_val_;
        else if (d->d_tag_ == 8)
            rela_sz = d->d_val_;
        else if (d->d_tag_ == 9)
            rela_ent = d->d_val_;
    }
    if (rela_off == 0 || rela_sz == 0 || rela_ent < sizeof(struct elf64_rela_u))
        return;
    for (u64 off = 0; off + rela_ent <= rela_sz; off += rela_ent)
    {
        const struct elf64_rela_u *r = (const struct elf64_rela_u *)(base + rela_off + off);
        if ((r->r_info_ & 0xFFFFFFFFULL) == 8ULL)
        {
            u64 *target = (u64 *)(base + r->r_offset_);
            *target = base + (u64)r->r_addend_;
        }
    }
}
void __tin_crt0_start(u64 *sp, const void *ehdr_addr)
{
    apply_pie_relocs((const struct elf64_ehdr_u *)ehdr_addr);
    int argc = (int)sp[0];
    char **argv = (char **)(sp + 1);
    char **envp = argv + argc + 1;
    u64 *aux = (u64 *)envp;
    while (*aux)
        aux++;
    aux++;
    const u8 *at_rand = (const u8 *)0;
    while (aux[0] != 0ULL)
    {
        if (aux[0] == 25ULL)
            at_rand = (const u8 *)(usize)aux[1];
        aux += 2;
    }
    usize canary = 0;
    if (at_rand)
    {
        for (usize i = 0; i < sizeof(canary); i++)
            canary = (canary << 8) | (usize)at_rand[i];
    }
    else
    {
        tin_rand_fill(&canary, sizeof(canary));
    }
    canary &= ~0xFFULL;
    if (canary == 0)
        canary = 0x595E9FB7A3D14200ULL;
    __stack_chk_guard = canary;
    tin_tcb__[0] = (u64)(usize)tin_tcb__;
    tin_tcb__[5] = canary;
    tin_raw_call1(SYS_SET_TLS, (i64)(usize)tin_tcb__);
    if (__preinit_array_start && __preinit_array_end)
    {
        for (void (**fn)(void) = __preinit_array_start; fn < __preinit_array_end; fn++)
        {
            if (*fn)
                (*fn)();
        }
    }
    if (__init_array_start && __init_array_end)
    {
        for (void (**fn)(void) = __init_array_start; fn < __init_array_end; fn++)
        {
            if (*fn)
                (*fn)();
        }
    }
    int rc = main(argc, argv, envp);
    if (__fini_array_start && __fini_array_end)
    {
        isize cnt = __fini_array_end - __fini_array_start;
        for (isize i = cnt - 1; i >= 0; i--)
        {
            if (__fini_array_start[i])
                __fini_array_start[i]();
        }
    }
    tin_proc_exit(rc);
}
__asm__(".section .text.entry\n"
        ".global _start\n"
        ".type _start, @function\n"
        "_start:\n"
        "   xor %rbp, %rbp\n"
        "   mov %rsp, %rdi\n"
        "   lea __ehdr_start(%rip), %rsi\n"
        "   andq $-16, %rsp\n"
        "   call __tin_crt0_start\n"
        "1: hlt\n"
        "   jmp 1b\n");

// end