// ioapic.c
// last updated: 15/12/2026
#include "arch/ioapic.h"
#include "arch/acpi.h"
#include "arch/apic.h"
#include "mm/vmm.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#define MAX_HANDLERS_PER_VEC 4
#define MAX_GSI_MAP 256
struct irq_slot
{
    irq_handler_fn fn_;
    void *ctx_;
};
struct ioapic_chip
{
    volatile u32 *mmio_;
    u32 gsi_base_;
    u32 gsi_count_;
};
static struct ioapic_chip ioapic_chips__[ACPI_MAX_IOAPICS];
static int ioapic_chip_cnt__ = 0;
static bool is_ioapic_init__ = false;
static smp_spinlock_t ioapic_lock__ = SMP_SPINLOCK_INIT;
static smp_spinlock_t irq_lock__ = SMP_SPINLOCK_INIT;
static u64 irq_vec_bitmap__[3] = {0, 0, 0};
static u8 gsi_to_vec__[MAX_GSI_MAP];
static struct irq_slot irq_slots__[IRQ_VEC_COUNT][MAX_HANDLERS_PER_VEC];
static u64 irq_counts__[IRQ_VEC_COUNT];
static u32 ioapic_chip_read(volatile u32 *mmio, u32 reg)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ioapic_lock__, &flags);
    mmio[0] = reg;
    u32 val = mmio[4];
    spin_unlock_irqrestore(&ioapic_lock__, flags);
    return val;
}
static void ioapic_chip_write(volatile u32 *mmio, u32 reg, u32 val)
{
    irq_flags_t flags;
    spin_lock_irqsave(&ioapic_lock__, &flags);
    mmio[0] = reg;
    mmio[4] = val;
    spin_unlock_irqrestore(&ioapic_lock__, flags);
}
static bool is_vec_bit_set__(int idx)
{
    return (irq_vec_bitmap__[idx / 64] & (1ULL << (idx % 64))) != 0;
}
static void set_vec_bit__(int idx)
{
    irq_vec_bitmap__[idx / 64] |= (1ULL << (idx % 64));
}
static void clr_vec_bit__(int idx)
{
    irq_vec_bitmap__[idx / 64] &= ~(1ULL << (idx % 64));
}
void ioapic__init(void)
{
    ioapic_chip_cnt__ = 0;
    is_ioapic_init__ = false;
    u32 total_gsis = 0;
    int cnt = acpi__fetch_ioapic_cnt();
    for (int i = 0; i < cnt && ioapic_chip_cnt__ < ACPI_MAX_IOAPICS; i++)
    {
        const struct acpi_ioapic_info *info = acpi__fetch_ioapic(i);
        if (!info || info->phys_addr_ == 0)
            continue;
        volatile u32 *mmio = (volatile u32 *)vmm__map_mmio(info->phys_addr_, 4096ULL);
        if (!mmio)
            continue;
        u32 ver = ioapic_chip_read(mmio, 0x01U);
        u32 max_redir = ((ver >> 16) & 0xFFU) + 1U;
        for (u32 pin = 0; pin < max_redir; pin++)
            ioapic_chip_write(mmio, 0x10U + pin * 2U, (1U << 16));
        ioapic_chips__[ioapic_chip_cnt__].mmio_ = mmio;
        ioapic_chips__[ioapic_chip_cnt__].gsi_base_ = info->gsi_base_;
        ioapic_chips__[ioapic_chip_cnt__].gsi_count_ = max_redir;
        ioapic_chip_cnt__++;
        total_gsis += max_redir;
    }
    if (ioapic_chip_cnt__ == 0)
    {
        u64 phys = acpi__fetch_ioapic_addr();
        if (phys)
        {
            volatile u32 *mmio = (volatile u32 *)vmm__map_mmio(phys, 4096ULL);
            if (mmio)
            {
                u32 ver = ioapic_chip_read(mmio, 0x01U);
                u32 max_redir = ((ver >> 16) & 0xFFU) + 1U;
                for (u32 pin = 0; pin < max_redir; pin++)
                    ioapic_chip_write(mmio, 0x10U + pin * 2U, (1U << 16));
                ioapic_chips__[0].mmio_ = mmio;
                ioapic_chips__[0].gsi_base_ = 0;
                ioapic_chips__[0].gsi_count_ = max_redir;
                ioapic_chip_cnt__ = 1;
                total_gsis = max_redir;
            }
        }
    }
    if (ioapic_chip_cnt__ == 0)
        return;
    outb(0x21, 0xFF);
    outb(0xA1, 0xFF);
    is_ioapic_init__ = true;
    serial__puts("kernel: IOAPIC initialized (chips=");
    serial__put_dec((u64)ioapic_chip_cnt__);
    serial__puts(", GSIs=");
    serial__put_dec((u64)total_gsis);
    serial__puts(")\n");
}
bool is_ioapic_ready(void)
{
    return is_ioapic_init__;
}
void ioapic__route_irq_ex(u32 gsi, u8 vector, u32 apic_id, bool is_level, bool is_active_low)
{
    if (!is_ioapic_init__)
        return;
    for (int i = 0; i < ioapic_chip_cnt__; i++)
    {
        u32 base = ioapic_chips__[i].gsi_base_;
        u32 cnt = ioapic_chips__[i].gsi_count_;
        if (gsi >= base && (gsi - base) < cnt)
        {
            u32 pin = gsi - base;
            u32 lo = (u32)vector;
            if (is_active_low)
                lo |= (1U << 13);
            if (is_level)
                lo |= (1U << 15);
            u32 hi = (apic_id & 0xFFU) << 24;
            ioapic_chip_write(ioapic_chips__[i].mmio_, 0x10U + pin * 2U + 1U, hi);
            ioapic_chip_write(ioapic_chips__[i].mmio_, 0x10U + pin * 2U, lo);
            return;
        }
    }
}
void ioapic__route_irq(u8 gsi, u8 vector, u8 apic_id, bool level_low)
{
    ioapic__route_irq_ex((u32)gsi, vector, (u32)apic_id, level_low, level_low);
}
void ioapic__mask_irq(u32 gsi)
{
    if (!is_ioapic_init__)
        return;
    for (int i = 0; i < ioapic_chip_cnt__; i++)
    {
        u32 base = ioapic_chips__[i].gsi_base_;
        u32 cnt = ioapic_chips__[i].gsi_count_;
        if (gsi >= base && (gsi - base) < cnt)
        {
            u32 pin = gsi - base;
            u32 lo = ioapic_chip_read(ioapic_chips__[i].mmio_, 0x10U + pin * 2U);
            ioapic_chip_write(ioapic_chips__[i].mmio_, 0x10U + pin * 2U, lo | (1U << 16));
            return;
        }
    }
}
u8 irq__alloc_vectors(int count)
{
    if (count <= 0 || count > IRQ_VEC_COUNT)
        return 0;
    int align = 1;
    while (align < count)
        align <<= 1;
    irq_flags_t flags;
    spin_lock_irqsave(&irq_lock__, &flags);
    for (int start = 0; start + count <= IRQ_VEC_COUNT; start += align)
    {
        bool is_free = true;
        for (int k = 0; k < count; k++)
        {
            if (is_vec_bit_set__(start + k))
            {
                is_free = false;
                break;
            }
        }
        if (is_free)
        {
            for (int k = 0; k < count; k++)
                set_vec_bit__(start + k);
            spin_unlock_irqrestore(&irq_lock__, flags);
            return (u8)(IRQ_VEC_BASE + start);
        }
    }
    spin_unlock_irqrestore(&irq_lock__, flags);
    return 0;
}
u8 irq__alloc_vector(void)
{
    return irq__alloc_vectors(1);
}
u8 irq__alloc_msi_vector(void)
{
    return irq__alloc_vectors(1);
}
u8 irq__alloc_gsi_vector(u32 gsi)
{
    if (gsi >= MAX_GSI_MAP)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&irq_lock__, &flags);
    if (gsi_to_vec__[gsi] != 0)
    {
        u8 existing = gsi_to_vec__[gsi];
        spin_unlock_irqrestore(&irq_lock__, flags);
        return existing;
    }
    for (int i = 0; i < IRQ_VEC_COUNT; i++)
    {
        if (!is_vec_bit_set__(i))
        {
            set_vec_bit__(i);
            u8 vec = (u8)(IRQ_VEC_BASE + i);
            gsi_to_vec__[gsi] = vec;
            spin_unlock_irqrestore(&irq_lock__, flags);
            return vec;
        }
    }
    spin_unlock_irqrestore(&irq_lock__, flags);
    return 0;
}
void irq__free_vector(u8 vector)
{
    if (vector < IRQ_VEC_BASE || vector >= IRQ_VEC_BASE + IRQ_VEC_COUNT)
        return;
    int idx = (int)(vector - IRQ_VEC_BASE);
    irq_flags_t flags;
    spin_lock_irqsave(&irq_lock__, &flags);
    for (int i = 0; i < MAX_HANDLERS_PER_VEC; i++)
    {
        __atomic_store_n(&irq_slots__[idx][i].fn_, (irq_handler_fn)0, __ATOMIC_RELEASE);
        irq_slots__[idx][i].ctx_ = 0;
    }
    for (int g = 0; g < MAX_GSI_MAP; g++)
    {
        if (gsi_to_vec__[g] == vector)
            gsi_to_vec__[g] = 0;
    }
    clr_vec_bit__(idx);
    spin_unlock_irqrestore(&irq_lock__, flags);
}
bool irq__register(u8 vector, irq_handler_fn fn, void *ctx)
{
    if (!fn || vector < IRQ_VEC_BASE || vector >= IRQ_VEC_BASE + IRQ_VEC_COUNT)
        return false;
    int idx = (int)(vector - IRQ_VEC_BASE);
    irq_flags_t flags;
    spin_lock_irqsave(&irq_lock__, &flags);
    set_vec_bit__(idx);
    for (int i = 0; i < MAX_HANDLERS_PER_VEC; i++)
    {
        if (!irq_slots__[idx][i].fn_)
        {
            irq_slots__[idx][i].ctx_ = ctx;
            __atomic_store_n(&irq_slots__[idx][i].fn_, fn, __ATOMIC_RELEASE);
            spin_unlock_irqrestore(&irq_lock__, flags);
            return true;
        }
    }
    spin_unlock_irqrestore(&irq_lock__, flags);
    return false;
}
void irq__unregister(u8 vector, irq_handler_fn fn, void *ctx)
{
    if (!fn || vector < IRQ_VEC_BASE || vector >= IRQ_VEC_BASE + IRQ_VEC_COUNT)
        return;
    int idx = (int)(vector - IRQ_VEC_BASE);
    irq_flags_t flags;
    spin_lock_irqsave(&irq_lock__, &flags);
    for (int i = 0; i < MAX_HANDLERS_PER_VEC; i++)
    {
        if (irq_slots__[idx][i].fn_ == fn && irq_slots__[idx][i].ctx_ == ctx)
        {
            __atomic_store_n(&irq_slots__[idx][i].fn_, (irq_handler_fn)0, __ATOMIC_RELEASE);
            break;
        }
    }
    spin_unlock_irqrestore(&irq_lock__, flags);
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
            irq_handler_fn fn = __atomic_load_n(&irq_slots__[idx][i].fn_, __ATOMIC_ACQUIRE);
            if (fn)
            {
                void *ctx = irq_slots__[idx][i].ctx_;
                fn(ctx);
            }
        }
    }
    lapic__eoi();
}

// end