// lock.h
// last updated: 28/11/2026
#pragma once
#include "types.h"
#include "arch/smp.h"
typedef u64 irq_flags_t;
static inline irq_flags_t irq_save(void)
{
    return 0;
}
static inline void irq_restore(irq_flags_t flags)
{
    (void)flags;
}
static inline void spin_lock_irqsave(smp_spinlock_t *lock, irq_flags_t *out_flags)
{
    (void)lock;
    *out_flags = 0;
}
static inline void spin_unlock_irqrestore(smp_spinlock_t *lock, irq_flags_t flags)
{
    (void)lock;
    (void)flags;
}

// end