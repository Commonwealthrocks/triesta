// ioapic.c
// last updated: 19/11/2026
#include "arch/ioapic.h"
#include "arch/acpi.h"
#include "arch/apic.h"
#include "mm/vmm.h"
#include "core/lock.h"
#include "core/serial.h"
#define MAX_HANDLERS_PER_VEC 4
struct irq_slot
{
    irq_handler_fn fn_;
    void *ctx_;
};
static volatile u32 *ioapic_mmio__ = 0;
static u32 ioapic_max_redir__ = 0;
static bool ioapic_ready__ = false;
static u8 next_msi_vec__ = 48;
static smp_spinlock_t irq_lock__ = SMP_SPINLOCK_INIT;
static struct irq_slot irq_slots__[IRQ_VEC_COUNT][MAX_HANDLERS_PER_VEC];
static u64 irq_counts__[IRQ_VEC_COUNT];
static u32 ioapic_read(u32 reg)
{
    ioapic_mmio__[0] = reg;
    return ioapic_mmio__[4];
}
static void ioapic_write(u32 reg, u32 val)
{
    ioapic_mmio__[0] = reg;
    ioapic_mmio__[4] = val;
}
void ioapic__init(void)
{
    u64 phys = acpi__fetch_ioapic_addr();
    if (!phys)
        return;
    ioapic_mmio__ = (volatile u32 *)vmm__map_mmio(phys, 4096ULL);
    if (!ioapic_mmio__)
        return;
    u32 ver = ioapic_read(0x01U);
    ioapic_max_redir__ = ((ver >> 16) & 0xFFU) + 1U;
    for (u32 i = 0; i < ioapic_max_redir__; i++)
        ioapic_write(0x10U + i * 2U, (1U << 16));
    ioapic_ready__ = true;
    serial__puts("kernel: IOAPIC initialized (GSIs=");
    serial__put_dec(ioapic_max_redir__);
    serial__puts(")\n");
}
bool is_ioapic_ready(void)
{
    return ioapic_ready__;
}
void ioapic__route_irq(u8 gsi, u8 vector, u8 apic_id, bool level_low)
{
    if (!ioapic_ready__ || (u32)gsi >= ioapic_max_redir__)
        return;
    u32 lo = (u32)vector;
    if (level_low)
        lo |= (1U << 13) | (1U << 15);
    u32 hi = (u32)apic_id << 24;
    ioapic_write(0x10U + (u32)gsi * 2U + 1U, hi);
    ioapic_write(0x10U + (u32)gsi * 2U, lo);
}
u8 irq__alloc_msi_vector(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&irq_lock__, &flags);
    u8 vec = next_msi_vec__;
    if (next_msi_vec__ < (IRQ_VEC_BASE + IRQ_VEC_COUNT - 1))
        next_msi_vec__++;
    else
        next_msi_vec__ = 48;
    spin_unlock_irqrestore(&irq_lock__, flags);
    return vec;
}
bool irq__register(u8 vector, irq_handler_fn fn, void *ctx)
{
    if (!fn || vector < IRQ_VEC_BASE || vector >= IRQ_VEC_BASE + IRQ_VEC_COUNT)
        return false;
    int idx = (int)(vector - IRQ_VEC_BASE);
    irq_flags_t flags;
    spin_lock_irqsave(&irq_lock__, &flags);
    for (int i = 0; i < MAX_HANDLERS_PER_VEC; i++)
    {
        if (!irq_slots__[idx][i].fn_)
        {
            irq_slots__[idx][i].fn_ = fn;
            irq_slots__[idx][i].ctx_ = ctx;
            spin_unlock_irqrestore(&irq_lock__, flags);
            return true;
        }
    }
    spin_unlock_irqrestore(&irq_lock__, flags);
    return false;
}
u64 irq__fetch_vector_count(u8 vector)
{
    if (vector < IRQ_VEC_BASE || vector >= IRQ_VEC_BASE + IRQ_VEC_COUNT)
        return 0;
    return __atomic_load_n(&irq_counts__[vector - IRQ_VEC_BASE], __ATOMIC_RELAXED);
}
void irq__dispatch(u64 vector)
{
    if (vector >= IRQ_VEC_BASE && vector < IRQ_VEC_BASE + IRQ_VEC_COUNT)
    {
        int idx = (int)(vector - IRQ_VEC_BASE);
        __atomic_add_fetch(&irq_counts__[idx], 1ULL, __ATOMIC_RELAXED);
        for (int i = 0; i < MAX_HANDLERS_PER_VEC; i++)
        {
            irq_handler_fn fn = irq_slots__[idx][i].fn_;
            void *ctx = irq_slots__[idx][i].ctx_;
            if (fn)
                fn(ctx);
        }
    }
    lapic__eoi();
}

// end