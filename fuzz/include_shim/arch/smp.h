// smp.h
// last updated: 28/11/2026
#pragma once
#include "types.h"
typedef volatile int smp_spinlock_t;
#define SMP_SPINLOCK_INIT 0
static inline void smp__lock(smp_spinlock_t *l)
{
    (void)l;
}
static inline void smp__unlock(smp_spinlock_t *l)
{
    (void)l;
}
static inline bool smp__trylock(smp_spinlock_t *l)
{
    (void)l;
    return true;
}
static inline int smp__fetch_cpu_id(void)
{
    return 0;
}
struct task;
struct task **smp__fetch_cur_task_ptr(void);

// end