// gdt.c
// last updated: 17/11/2026
#include "core/gdt.h"
#include "arch/smp.h"
#include "dlib/string.h"
#include "mm/pmm.h"
// 0:null 1:kcode 2:kdata 3:ucode32 4:udata64 5:ucode64 6-7:TSS
u64 gdt__[8];
struct tss_entry tss__;
static u8 bsp_ist_stacks__[3][8192] __attribute__((aligned(16)));
struct gdt_ptr
{
    u16 limit_;
    u64 base_;
} __attribute__((packed));
static struct gdt_ptr gp__;
static void set_gdt_entry(int num, u64 base, u64 limit, u8 access, u8 gran)
{
    u64 entry = 0;
    entry |= (limit & 0xFFFF);
    entry |= ((base & 0xFFFFFF) << 16);
    entry |= ((u64)access << 40);
    entry |= ((limit >> 16) & 0x0F) << 48;
    entry |= ((u64)(gran & 0xF0) << 48);
    entry |= ((base >> 24) & 0xFF) << 56;
    gdt__[num] = entry;
}
void tss__set_rsp0(u64 rsp0)
{
    struct per_cpu *cpu = smp__fetch_cur_cpu();
    if (cpu)
        cpu->tss_.rsp0_ = rsp0;
    if (!cpu || cpu->cpu_id_ == 0)
        tss__.rsp0_ = rsp0;
}
void gdt__init(void)
{
    gp__.limit_ = (sizeof(u64) * 8) - 1;
    gp__.base_ = (u64)&gdt__;
    memset(&tss__, 0, sizeof(struct tss_entry));
    tss__.iopb_off_ = sizeof(struct tss_entry);
    tss__.ist1_ = (u64)&bsp_ist_stacks__[0][8192];
    tss__.ist2_ = (u64)&bsp_ist_stacks__[1][8192];
    tss__.ist3_ = (u64)&bsp_ist_stacks__[2][8192];
    gdt__[0] = 0;
    set_gdt_entry(1, 0, 0, 0x9A, 0x20);
    set_gdt_entry(2, 0, 0xFFFFF, 0x92, 0xC0);
    set_gdt_entry(3, 0, 0xFFFFF, 0xFA, 0xCF);
    set_gdt_entry(4, 0, 0xFFFFF, 0xF2, 0xCF);
    set_gdt_entry(5, 0, 0, 0xFA, 0x20);
    u64 tss_base = (u64)&tss__;
    u64 tss_limit = sizeof(struct tss_entry) - 1;
    set_gdt_entry(6, tss_base, tss_limit, 0x89, 0);
    gdt__[7] = tss_base >> 32;
    __asm__ __volatile__("lgdt %0" : : "m"(gp__));
    __asm__ __volatile__(
        "mov $0x10, %%ax\n\t"
        "mov %%ax, %%ds\n\t"
        "mov %%ax, %%es\n\t"
        "mov %%ax, %%fs\n\t"
        "mov %%ax, %%gs\n\t"
        "mov %%ax, %%ss\n\t"
        "pushq $0x08\n\t"
        "pushq $1f\n\t"
        "retfq\n\t"
        "1:\n\t"
        : : : "rax");
    __asm__ __volatile__("ltr %%ax" : : "a"(0x30));
}

// end