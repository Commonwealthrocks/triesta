// dev_lock.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#include "core/lock.h"
struct dev_lock
{
    smp_spinlock_t meta_lock__;
    volatile int is_locked__;
    int owner_pid_;
    int rec_depth_;
    irq_flags_t saved_flags_;
};
#ifdef __cplusplus
extern "C"
{
#endif
    void dev_lock__init(struct dev_lock *lock);
    int dev_lock__acq(struct dev_lock *lock);
    int dev_lock__try_acq(struct dev_lock *lock);
    void dev_lock__rel(struct dev_lock *lock);
    void dev_lock__force_unlock(struct dev_lock *lock, int pid);
#ifdef __cplusplus
}
#endif

// end