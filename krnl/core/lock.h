// lock.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
#include "arch/smp.h"
typedef u64 irq_flags_t;
static inline irq_flags_t irq_save(void)
{
    irq_flags_t flags;
    __asm__ __volatile__(
        "pushfq\n\t"
        "popq %0\n\t"
        "cli"
        : "=r"(flags)
        :
        : "memory");
    return flags;
}
static inline void irq_restore(irq_flags_t flags)
{
    __asm__ __volatile__(
        "pushq %0\n\t"
        "popfq"
        :
        : "r"(flags)
        : "memory", "cc");
}
static inline bool is_irq_enabled(void)
{
    u64 rflags;
    __asm__ __volatile__(
        "pushfq\n\t"
        "popq %0"
        : "=r"(rflags)
        :
        : "memory");
    return (rflags & 0x200ULL) != 0;
}
static inline void spin_lock_irqsave(smp_spinlock_t *lock, irq_flags_t *out_flags)
{
    *out_flags = irq_save();
    smp__lock(lock);
}
static inline void spin_unlock_irqrestore(smp_spinlock_t *lock, irq_flags_t flags)
{
    smp__unlock(lock);
    irq_restore(flags);
}

// end