// wait.h
// last updated: 26/12/2026
#pragma once
#include "types.h"
#include "core/task.h"
#include "core/lock.h"
struct wait_queue_entry
{
    struct task *task_;
    struct wait_queue_entry *next_;
};
struct wait_queue
{
    smp_spinlock_t lock__;
    struct wait_queue_entry *head_;
};
struct kmutex
{
    volatile u32 state_;
    struct wait_queue wq_;
};
#define KMUTEX_INIT {0U, {SMP_SPINLOCK_INIT, 0}}
void wq__init(struct wait_queue *wq);
void wq__sleep(struct wait_queue *wq);
void wq__sleep_unlock(struct wait_queue *wq, smp_spinlock_t *lock, irq_flags_t *flags);
void wq__sleep_timeout(struct wait_queue *wq, u64 wake_tick);
void wq__sleep_unlock_timeout(struct wait_queue *wq, smp_spinlock_t *lock, irq_flags_t *flags, u64 wake_tick);
void wq__sleep_seq(struct wait_queue *wq, volatile u64 *seq_ptr, u64 seen_seq, bool has_timeout, u64 wake_tick);
void wq__wake_one(struct wait_queue *wq);
void wq__wake_all(struct wait_queue *wq);
void kmutex__init(struct kmutex *m);
void kmutex__lock(struct kmutex *m);
bool kmutex__trylock(struct kmutex *m);
void kmutex__unlock(struct kmutex *m);

// end