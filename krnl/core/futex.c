// futex.c
// last updated: 21/12/2026
#include "core/futex.h"
#include "core/lock.h"
#include "core/task.h"
#include "arch/smp.h"
#include "mm/vmm.h"
#include "posix/errno.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#define FUTEX_BUCKETS 64
struct futex_waiter
{
    u64 key_space_;
    u64 key_off_;
    struct task *task_;
    bool woken_;
    struct futex_waiter *next_;
};
struct futex_bucket
{
    smp_spinlock_t lock__;
    struct futex_waiter *head_;
};
static struct futex_bucket futex_buckets__[FUTEX_BUCKETS];
extern volatile u64 timer_ticks__;
static void futex__key(u64 cr3, u64 uaddr, u64 *out_space, u64 *out_off)
{
    u64 shared_phys = 0;
    if (vmm__fetch_user_shared_phys((u64 *)cr3, uaddr, &shared_phys))
    {
        *out_space = shared_phys;
        *out_off = (uaddr & 0xFFFULL);
        return;
    }
    *out_space = cr3;
    *out_off = uaddr;
}
static u32 futex__hash(u64 key_space, u64 key_off)
{
    u64 h = (key_space >> 12) ^ (key_off >> 2) ^ (key_off >> 14);
    return (u32)(h & (FUTEX_BUCKETS - 1U));
}
static bool is_futex_addr_valid(u64 uaddr)
{
    if ((uaddr & 3ULL) != 0)
        return false;
    if (uaddr < 0x400000000ULL || uaddr > (0x8000000000ULL - sizeof(i32)))
        return false;
    return true;
}
int futex__wait(u64 uaddr, i32 expected, u64 timeout_ns)
{
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->cr3_)
        return -err_inval;
    if (!is_futex_addr_valid(uaddr))
        return -err_fault;
    i32 cur_val = 0;
    if (uaccess__from_user(&cur_val, (const void *)uaddr, sizeof(i32)) != 0)
        return -err_fault;
    if (cur_val != expected)
        return -err_again;
    u64 cr3 = cur_task->cr3_;
    u64 key_space = 0;
    u64 key_off = 0;
    struct futex_bucket *b = 0;
    struct futex_waiter waiter;
    irq_flags_t flags;
    for (;;)
    {
        futex__key(cr3, uaddr, &key_space, &key_off);
        b = &futex_buckets__[futex__hash(key_space, key_off)];
        spin_lock_irqsave(&b->lock__, &flags);
        u64 cur_space = 0;
        u64 cur_off = 0;
        futex__key(cr3, uaddr, &cur_space, &cur_off);
        if (cur_space == key_space && cur_off == key_off)
            break;
        spin_unlock_irqrestore(&b->lock__, flags);
    }
    waiter.key_space_ = key_space;
    waiter.key_off_ = key_off;
    waiter.task_ = cur_task;
    waiter.woken_ = false;
    waiter.next_ = 0;
    if (!vmm__read_user_i32_atomic((u64 *)cr3, uaddr, &cur_val))
    {
        spin_unlock_irqrestore(&b->lock__, flags);
        return -err_fault;
    }
    if (cur_val != expected)
    {
        spin_unlock_irqrestore(&b->lock__, flags);
        return -err_again;
    }
    waiter.next_ = b->head_;
    b->head_ = &waiter;
    u64 deadline = 0;
    bool has_timeout = (timeout_ns > 0);
    if (has_timeout)
    {
        u64 ticks = (timeout_ns / 4000000ULL) + ((timeout_ns % 4000000ULL) ? 1ULL : 0ULL);
        if (ticks == 0)
            ticks = 1;
        deadline = timer_ticks__ + ticks;
        cur_task->wake_tick_ = deadline;
        cur_task->state_ = _task_sleeping;
        sched__arm_sleep_tick(deadline);
    }
    else
    {
        cur_task->state_ = _task_waiting;
    }
    __asm__ __volatile__("mfence" ::: "memory");
    if (cur_task->state_ != _task_dead && task__pending_unblocked(cur_task) != 0)
        cur_task->state_ = _task_running;
    spin_unlock_irqrestore(&b->lock__, flags);
    bool timed_out = false;
    bool signaled = false;
    bool sent_resched = false;
    while (!__atomic_load_n(&waiter.woken_, __ATOMIC_ACQUIRE))
    {
        if (cur_task->state_ == _task_dead)
        {
            signaled = true;
            break;
        }
        if (task__pending_unblocked(cur_task) != 0)
        {
            cur_task->state_ = _task_running;
            signaled = true;
            break;
        }
        if (has_timeout && timer_ticks__ >= deadline)
        {
            timed_out = true;
            cur_task->state_ = _task_running;
            break;
        }
        if (!sent_resched && (cur_task->state_ == _task_waiting || cur_task->state_ == _task_sleeping))
        {
            sent_resched = true;
            smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
        }
        irq_flags_t wf = irq_save();
        if ((cur_task->state_ == _task_waiting || cur_task->state_ == _task_sleeping) &&
            !__atomic_load_n(&waiter.woken_, __ATOMIC_ACQUIRE))
        {
            __asm__ __volatile__("sti\n\thlt\n\tcli");
            irq_restore(wf);
        }
        else
        {
            irq_restore(wf);
            irq_flags_t bf;
            spin_lock_irqsave(&b->lock__, &bf);
            if (!__atomic_load_n(&waiter.woken_, __ATOMIC_ACQUIRE) &&
                cur_task->state_ != _task_dead &&
                task__pending_unblocked(cur_task) == 0)
            {
                if (!has_timeout)
                {
                    cur_task->state_ = _task_waiting;
                    sent_resched = false;
                }
                else if (timer_ticks__ < deadline)
                {
                    cur_task->state_ = _task_sleeping;
                    sched__arm_sleep_tick(deadline);
                    sent_resched = false;
                }
            }
            spin_unlock_irqrestore(&b->lock__, bf);
        }
    }
    irq_flags_t end_flags;
    spin_lock_irqsave(&b->lock__, &end_flags);
    struct futex_waiter **pp = &b->head_;
    while (*pp)
    {
        if (*pp == &waiter)
        {
            *pp = waiter.next_;
            break;
        }
        pp = &(*pp)->next_;
    }
    bool was_woken = __atomic_load_n(&waiter.woken_, __ATOMIC_ACQUIRE);
    if (cur_task->state_ != _task_dead)
        cur_task->state_ = _task_running;
    spin_unlock_irqrestore(&b->lock__, end_flags);
    if (was_woken)
        return 0;
    if (timed_out)
        return -err_timedout;
    if (signaled)
        return -err_intr;
    return -err_intr;
}
int futex__wake(u64 uaddr, i32 max_wake)
{
    if (!cur_task || !cur_task->cr3_)
        return -err_inval;
    if (!is_futex_addr_valid(uaddr))
        return -err_fault;
    if (max_wake <= 0)
        return 0;
    i32 dummy = 0;
    if (uaccess__from_user(&dummy, (const void *)uaddr, sizeof(i32)) != 0)
        return -err_fault;
    u64 cr3 = cur_task->cr3_;
    u64 key_space = 0;
    u64 key_off = 0;
    futex__key(cr3, uaddr, &key_space, &key_off);
    struct futex_bucket *b = &futex_buckets__[futex__hash(key_space, key_off)];
    int woken = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&b->lock__, &flags);
    struct futex_waiter *curr = b->head_;
    while (curr && woken < max_wake)
    {
        if (!curr->woken_ && curr->key_space_ == key_space && curr->key_off_ == key_off && curr->task_)
        {
            __atomic_store_n(&curr->woken_, true, __ATOMIC_RELEASE);
            if (curr->task_->state_ == _task_waiting || curr->task_->state_ == _task_sleeping)
            {
                curr->task_->state_ = _task_running;
                if (curr->task_->assigned_cpu_ != smp__fetch_cpu_id())
                    smp__send_ipi(curr->task_->assigned_cpu_, IPI_RESCHEDULE);
            }
            woken++;
        }
        curr = curr->next_;
    }
    spin_unlock_irqrestore(&b->lock__, flags);
    return woken;
}

// end