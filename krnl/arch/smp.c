// smp.c
// last updated: 23/12/2026
#include "smp.h"
#include "apic.h"
#include "acpi.h"
#include "cpu.h"
#include "tsc.h"
#include "trampoline_data.h"
#include "core/serial.h"
#include "core/io.h"
#include "dlib/string.h"
#include "mm/pmm.h"
#include "core/lock.h"
#include "core/task.h"
static struct per_cpu smp_cpus__[MAX_CPUS];
static i32 smp_total_cores__ = 1;
static i32 smp_online_cores__ = 1;
static u32 smp_lapic_cnt__ = 40000;
static smp_spinlock_t tlb_lock__ = SMP_SPINLOCK_INIT;
static smp_spinlock_t ipi_lock__ = SMP_SPINLOCK_INIT;
static volatile u64 tlb_gen__ = 0;
static volatile u64 tlb_acked_gen__[MAX_CPUS];
static volatile u64 tlb_req_cr3__ = 0;
static volatile u64 tlb_req_vaddr__ = 0;
static volatile u64 tlb_req_pages__ = 0;
int smp__fetch_cpu_id(void)
{
    i32 id;
    __asm__ __volatile__("movl %%gs:0, %0" : "=r"(id));
    if (id >= 0 && id < MAX_CPUS && smp_cpus__[id].is_online_)
        return id;
    if (!is_apic_enabled())
        return 0;
    u32 lapic_id = lapic__fetch_id();
    for (int i = 0; i < MAX_CPUS; i++)
    {
        if (smp_cpus__[i].lapic_id_ == (i32)lapic_id)
            return smp_cpus__[i].cpu_id_;
    }
    return 0;
}
struct per_cpu *smp__fetch_cur_cpu(void)
{
    return &smp_cpus__[smp__fetch_cpu_id()];
}
struct task **smp__fetch_cur_task_ptr(void)
{
    return &smp_cpus__[smp__fetch_cpu_id()].run_task_;
}
int smp__fetch_online_cpus(void)
{
    return smp_online_cores__ > 0 ? smp_online_cores__ : 1;
}
int smp__fetch_total_cpus(void)
{
    return smp_total_cores__ > 0 ? smp_total_cores__ : 1;
}
struct per_cpu *smp__fetch_cpu(int cpu_id)
{
    if (cpu_id < 0 || cpu_id >= MAX_CPUS)
        return 0;
    return &smp_cpus__[cpu_id];
}
static void io_delay_ms(int ms)
{
    if (ms > 0)
        tsc__delay_ms((u64)ms);
}
static void smp__setup_gdt(int cpu_id, u64 rsp0)
{
    struct per_cpu *cpu = &smp_cpus__[cpu_id];
    memset(cpu->gdt_, 0, sizeof(cpu->gdt_));
    memset(&cpu->tss_, 0, sizeof(struct tss_entry));
    cpu->tss_.rsp0_ = rsp0;
    cpu->tss_.ist1_ = (u64)&cpu->ist_stacks_[0][8192];
    cpu->tss_.ist2_ = (u64)&cpu->ist_stacks_[1][8192];
    cpu->tss_.ist3_ = (u64)&cpu->ist_stacks_[2][8192];
    cpu->tss_.iopb_off_ = sizeof(struct tss_entry);
    extern u64 gdt__[8];
    for (int i = 0; i < 6; i++)
        cpu->gdt_[i] = gdt__[i];
    u64 tss_base = (u64)&cpu->tss_;
    u64 tss_limit = sizeof(struct tss_entry) - 1;
    u64 tss_low = (tss_limit & 0xFFFF) | ((tss_base & 0xFFFFFF) << 16) | (0x89ULL << 40) | (((tss_limit >> 16) & 0x0F) << 48) | (((tss_base >> 24) & 0xFF) << 56);
    u64 tss_high = tss_base >> 32;
    cpu->gdt_[6] = tss_low;
    cpu->gdt_[7] = tss_high;
    struct
    {
        u16 limit_;
        u64 base_;
    } __attribute__((packed)) gp;
    gp.limit_ = (sizeof(u64) * 8) - 1;
    gp.base_ = (u64)cpu->gdt_;
    __asm__ __volatile__("lgdt %0" : : "m"(gp));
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
    u32 gs_low = (u64)cpu & 0xFFFFFFFFU;
    u32 gs_high = (u64)cpu >> 32;
    __asm__ __volatile__("wrmsr" : : "c"(0xC0000101), "a"(gs_low), "d"(gs_high));
    __asm__ __volatile__("wrmsr" : : "c"(0xC0000102), "a"(0), "d"(0));
}
void smp__ap_main(u64 cpu_id)
{
    if (cpu_id >= MAX_CPUS)
    {
        while (1)
            __asm__ __volatile__("hlt");
    }
    struct per_cpu *cpu = &smp_cpus__[cpu_id];
    smp__setup_gdt((int)cpu_id, cpu->kern_stack_);
    extern struct idt_ptr
    {
        u16 limit_;
        u64 base_;
    } __attribute__((packed)) idtp__;
    __asm__ __volatile__("lidt %0" : : "m"(idtp__));
    lapic__enable_msr();
    lapic__set(LAPIC_SVR, 0x1FF);
    lapic__set(LAPIC_TPR, 0);
    lapic__set(LAPIC_TIMER_DIV, 0x3);
    lapic__set(LAPIC_LVT_TIMER, LAPIC_TIMER_PERIODIC | 32);
    lapic__set(LAPIC_TIMER_INITCNT, smp_lapic_cnt__);
    fpu__init_hw();
    extern void video__init_pat_cpu(void);
    video__init_pat_cpu();
    extern void syscall__init_cpu(int cpu_id);
    syscall__init_cpu((int)cpu_id);
    volatile struct ap_mailbox *mb = (volatile struct ap_mailbox *)AP_TRAMPOLINE_ADDR;
    mb->is_ap_ready_ = 1;
    cpu->is_online_ = 1;
    __asm__ __volatile__("sti");
    while (1)
        __asm__ __volatile__("hlt");
}
static int smp__boot_ap(int cpu_id, int apic_id)
{
    struct per_cpu *cpu = &smp_cpus__[cpu_id];
    void *stack_mem = pmm__malloc_pages(4);
    if (!stack_mem)
        return 0;
    memset(stack_mem, 0, 16384);
    u64 stack_top = (u64)stack_mem + 16384;
    cpu->kern_stack_ = stack_top;
    volatile struct ap_mailbox *mb = (volatile struct ap_mailbox *)AP_TRAMPOLINE_ADDR;
    mb->target_stack_ = stack_top;
    mb->target_cpu_id_ = (u64)cpu_id;
    mb->entry_fn_ = (u64)smp__ap_main;
    mb->is_ap_ready_ = 0;
    mb->pml4_ = 0x1000;
    lapic__send_icr((u32)apic_id, 0x00004500U);
    io_delay_ms(10);
    if (!is_x2apic_enabled())
    {
        lapic__send_icr((u32)apic_id, 0x00008500U);
        io_delay_ms(1);
    }
    lapic__send_icr((u32)apic_id, 0x00004600U | 0x70U);
    io_delay_ms(1);
    if (!mb->is_ap_ready_)
    {
        lapic__send_icr((u32)apic_id, 0x00004600U | 0x70U);
        io_delay_ms(1);
    }
    int timeout = 500000;
    while (!mb->is_ap_ready_ && --timeout > 0)
        __asm__ __volatile__("pause");
    if (mb->is_ap_ready_)
    {
        cpu->is_online_ = 1;
        return 1;
    }
    return 0;
}
void smp__init(void)
{
    serial__puts("kernel: SMP: initializing...\n");
    int bsp_apic_id = 0;
    if (is_apic_enabled())
        bsp_apic_id = (int)lapic__fetch_id();
    memset(smp_cpus__, 0, sizeof(smp_cpus__));
    smp_cpus__[0].cpu_id_ = 0;
    smp_cpus__[0].lapic_id_ = bsp_apic_id;
    smp_cpus__[0].is_bsp_ = 1;
    smp_cpus__[0].is_online_ = 1;
    extern u64 cur_kern_stack__;
    smp_cpus__[0].kern_stack_ = cur_kern_stack__;
    smp_total_cores__ = 1;
    smp_online_cores__ = 1;
    smp__setup_gdt(0, smp_cpus__[0].kern_stack_);
    u32 bsp_low = (u64)&smp_cpus__[0] & 0xFFFFFFFFU;
    u32 bsp_high = (u64)&smp_cpus__[0] >> 32;
    __asm__ __volatile__("wrmsr" : : "c"(0xC0000101), "a"(bsp_low), "d"(bsp_high));
    __asm__ __volatile__("wrmsr" : : "c"(0xC0000102), "a"(0), "d"(0));
    pmm__enable_magazines();
    smp_lapic_cnt__ = lapic__fetch(LAPIC_TIMER_INITCNT);
    if (smp_lapic_cnt__ < 1000)
        smp_lapic_cnt__ = 40000;
    memcpy((void *)AP_TRAMPOLINE_ADDR, ap_trampoline_code, ap_trampoline_size);
    int acpi_cnt = acpi__fetch_cpu_cnt();
    serial__puts("kernel: SMP: CPU #0 (APIC ID ");
    serial__putc('0' + (bsp_apic_id % 10));
    serial__puts(") is BSP [OK]\n");
    for (int i = 0; i < acpi_cnt; i++)
    {
        struct smp_cpu_info *info = acpi__fetch_cpu(i);
        if (!info || info->is_bsp_ || (int)info->apic_id_ == bsp_apic_id)
            continue;
        if (smp_total_cores__ < MAX_CPUS)
        {
            int cpu_id = smp_total_cores__++;
            smp_cpus__[cpu_id].cpu_id_ = cpu_id;
            smp_cpus__[cpu_id].lapic_id_ = (int)info->apic_id_;
            smp_cpus__[cpu_id].is_bsp_ = 0;
            smp_cpus__[cpu_id].is_online_ = 0;
        }
    }
    for (int cpu_id = 1; cpu_id < smp_total_cores__; cpu_id++)
    {
        int apic_id = smp_cpus__[cpu_id].lapic_id_;
        if (smp__boot_ap(cpu_id, apic_id))
        {
            smp_online_cores__++;
            serial__puts("kernel: SMP: CPU #");
            serial__putc('0' + (cpu_id % 10));
            serial__puts(" (APIC ID ");
            serial__putc('0' + (apic_id % 10));
            serial__puts(") online\n");
        }
        else
        {
            serial__puts("kernel: SMP: CPU #");
            serial__putc('0' + (cpu_id % 10));
            serial__puts(" boot timed out\n");
        }
    }
    serial__puts("kernel: SMP: online CPUs: ");
    serial__putc('0' + (smp_online_cores__ % 10));
    serial__puts(".\n");
}
void smp__send_ipi(int target_cpu_id, u8 vector)
{
    if (target_cpu_id < 0 || target_cpu_id >= smp_total_cores__)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&ipi_lock__, &flags);
    if (target_cpu_id == smp__fetch_cpu_id())
    {
        lapic__send_icr(0U, 0x00044000U | vector);
        spin_unlock_irqrestore(&ipi_lock__, flags);
        return;
    }
    int lapic_id = smp_cpus__[target_cpu_id].lapic_id_;
    lapic__send_icr((u32)lapic_id, 0x00004000U | vector);
    spin_unlock_irqrestore(&ipi_lock__, flags);
}
void preempt__disable(void)
{
    irq_flags_t flags = irq_save();
    struct per_cpu *cpu = smp__fetch_cur_cpu();
    if (cpu)
        cpu->preempt_cnt_++;
    irq_restore(flags);
}
void preempt__enable(void)
{
    irq_flags_t flags = irq_save();
    struct per_cpu *cpu = smp__fetch_cur_cpu();
    if (cpu && cpu->preempt_cnt_ > 0)
        cpu->preempt_cnt_--;
    irq_restore(flags);
}
void smp__broadcast_ipi(u8 vector, int include_self)
{
    if (smp_online_cores__ <= 1)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&ipi_lock__, &flags);
    u32 shorthand = include_self ? 0x00084000U : 0x000C4000U;
    lapic__send_icr(0U, shorthand | vector);
    spin_unlock_irqrestore(&ipi_lock__, flags);
}
static void flush_local_tlb_range(u64 target_cr3, u64 vaddr, u64 num_pages)
{
    u64 cur_cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cur_cr3));
    extern u64 *kern_pml4__;
    bool is_global = (target_cr3 == 0) || ((target_cr3 & ~0xFFFULL) == ((u64)kern_pml4__ & ~0xFFFULL));
    if (!is_global && (cur_cr3 & ~0xFFFULL) != (target_cr3 & ~0xFFFULL))
        return;
    if (vaddr != 0 && num_pages >= 1ULL && num_pages <= 16ULL)
    {
        for (u64 i = 0; i < num_pages; i++)
        {
            u64 va = vaddr + (i << 12);
            __asm__ __volatile__("invlpg (%0)" : : "r"(va) : "memory");
        }
    }
    else
    {
        __asm__ __volatile__("mov %0, %%cr3" : : "r"(cur_cr3) : "memory");
    }
}
void smp__tlb_ack(void)
{
    int cid = smp__fetch_cpu_id();
    u64 gen = __atomic_load_n(&tlb_gen__, __ATOMIC_ACQUIRE);
    u64 req_cr3 = __atomic_load_n(&tlb_req_cr3__, __ATOMIC_RELAXED);
    u64 req_va = __atomic_load_n(&tlb_req_vaddr__, __ATOMIC_RELAXED);
    u64 req_pgs = __atomic_load_n(&tlb_req_pages__, __ATOMIC_RELAXED);
    flush_local_tlb_range(req_cr3, req_va, req_pgs);
    if (cid >= 0 && cid < MAX_CPUS)
        __atomic_store_n(&tlb_acked_gen__[cid], gen, __ATOMIC_RELEASE);
    lapic__eoi();
}
void smp__tlb_shootdown_range(u64 target_cr3, u64 vaddr, u64 num_pages)
{
    preempt__disable();
    flush_local_tlb_range(target_cr3, vaddr, num_pages);
    if (__atomic_load_n(&smp_online_cores__, __ATOMIC_ACQUIRE) <= 1)
    {
        preempt__enable();
        return;
    }
    int cur_cpu = smp__fetch_cpu_id();
    u32 target_mask = 0;
    extern u64 *kern_pml4__;
    bool is_global = (target_cr3 == 0) || ((target_cr3 & ~0xFFFULL) == ((u64)kern_pml4__ & ~0xFFFULL));
    for (int c = 0; c < smp_total_cores__ && c < MAX_CPUS; c++)
    {
        if (c == cur_cpu)
            continue;
        struct per_cpu *cpu = &smp_cpus__[c];
        if (!cpu->is_online_)
            continue;
        struct task *rt = __atomic_load_n(&cpu->run_task_, __ATOMIC_ACQUIRE);
        if (is_global || (rt && (rt->cr3_ & ~0xFFFULL) == (target_cr3 & ~0xFFFULL)))
            target_mask |= (1U << c);
    }
    if (target_mask != 0)
    {
        smp__lock(&tlb_lock__);
        __atomic_store_n(&tlb_req_cr3__, target_cr3, __ATOMIC_RELAXED);
        __atomic_store_n(&tlb_req_vaddr__, vaddr, __ATOMIC_RELAXED);
        __atomic_store_n(&tlb_req_pages__, num_pages, __ATOMIC_RELAXED);
        u64 want_gen = __atomic_add_fetch(&tlb_gen__, 1ULL, __ATOMIC_SEQ_CST);
        for (int c = 0; c < smp_total_cores__ && c < MAX_CPUS; c++)
        {
            if (target_mask & (1U << c))
                smp__send_ipi(c, IPI_TLB_SHOOTDOWN);
        }
        for (int wait = 0; wait < 20000000; wait++)
        {
            bool is_all_acked = true;
            for (int c = 0; c < smp_total_cores__ && c < MAX_CPUS; c++)
            {
                if ((target_mask & (1U << c)) &&
                    __atomic_load_n(&tlb_acked_gen__[c], __ATOMIC_ACQUIRE) < want_gen)
                {
                    is_all_acked = false;
                    break;
                }
            }
            if (is_all_acked)
                break;
            __asm__ __volatile__("pause");
        }
        smp__unlock(&tlb_lock__);
    }
    preempt__enable();
}
void smp__tlb_shootdown(u64 target_cr3, u64 vaddr)
{
    smp__tlb_shootdown_range(target_cr3, vaddr, vaddr ? 1ULL : 0ULL);
}
void smp__broadcast_tlb(u64 vaddr)
{
    smp__tlb_shootdown(0, vaddr);
}

// end