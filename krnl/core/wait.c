// wait.c
// last updated: 20/12/2026
#include "wait.h"
#include "core/lock.h"
extern volatile u64 timer_ticks__;
void wq__init(struct wait_queue *wq)
{
    if (!wq)
        return;
    wq->lock__ = SMP_SPINLOCK_INIT;
    wq->head_ = 0;
}
static void wq__sleep_common(struct wait_queue *wq, smp_spinlock_t *ext_lock, irq_flags_t *ext_flags, bool has_timeout, u64 wake_tick)
{
    (void)ext_flags;
    if (!wq || !cur_task)
        return;
    if (cur_task->state_ == _task_dead)
        return;
    if (has_timeout && timer_ticks__ >= wake_tick)
        return;
    struct wait_queue_entry entry;
    entry.task_ = cur_task;
    entry.next_ = 0;
    irq_flags_t local_flags = 0;
    if (!ext_lock)
        local_flags = irq_save();
    smp__lock(&wq->lock__);
    if (!wq->head_)
    {
        wq->head_ = &entry;
    }
    else
    {
        struct wait_queue_entry *curr = wq->head_;
        while (curr->next_)
            curr = curr->next_;
        curr->next_ = &entry;
    }
    int wait_state = has_timeout ? _task_sleeping : _task_waiting;
    if (has_timeout)
        cur_task->wake_tick_ = wake_tick;
    cur_task->state_ = wait_state;
    __asm__ __volatile__("mfence" ::: "memory");
    if (has_timeout)
        sched__arm_sleep_tick(wake_tick);
    if (task__pending_unblocked(cur_task) != 0 ||
        (has_timeout && timer_ticks__ >= wake_tick))
        cur_task->state_ = _task_running;
    smp__unlock(&wq->lock__);
    while (cur_task->state_ == wait_state)
    {
        if (task__pending_unblocked(cur_task) != 0 ||
            (has_timeout && timer_ticks__ >= wake_tick))
        {
            cur_task->state_ = _task_running;
            break;
        }
        if (ext_lock)
            smp__unlock(ext_lock);
        if (cur_task->state_ == wait_state &&
            task__pending_unblocked(cur_task) == 0 &&
            (!has_timeout || timer_ticks__ < wake_tick))
        {
            smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
            __asm__ __volatile__("sti\n\thlt\n\tcli");
        }
        if (ext_lock)
            smp__lock(ext_lock);
    }
    smp__lock(&wq->lock__);
    if (wq->head_ == &entry)
    {
        wq->head_ = entry.next_;
    }
    else if (wq->head_)
    {
        struct wait_queue_entry *curr = wq->head_;
        while (curr && curr->next_)
        {
            if (curr->next_ == &entry)
            {
                curr->next_ = entry.next_;
                break;
            }
            curr = curr->next_;
        }
    }
    smp__unlock(&wq->lock__);
    if (!ext_lock)
        irq_restore(local_flags);
}
void wq__sleep(struct wait_queue *wq)
{
    wq__sleep_common(wq, 0, 0, false, 0);
}
void wq__sleep_unlock(struct wait_queue *wq, smp_spinlock_t *lock, irq_flags_t *flags)
{
    wq__sleep_common(wq, lock, flags, false, 0);
}
void wq__sleep_timeout(struct wait_queue *wq, u64 wake_tick)
{
    wq__sleep_common(wq, 0, 0, true, wake_tick);
}
void wq__sleep_unlock_timeout(struct wait_queue *wq, smp_spinlock_t *lock, irq_flags_t *flags, u64 wake_tick)
{
    wq__sleep_common(wq, lock, flags, true, wake_tick);
}
void wq__wake_one(struct wait_queue *wq)
{
    if (!wq)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&wq->lock__, &flags);
    struct wait_queue_entry *curr = wq->head_;
    while (curr)
    {
        if (curr->task_ && (curr->task_->state_ == _task_waiting || curr->task_->state_ == _task_sleeping))
        {
            curr->task_->state_ = _task_running;
            if (curr->task_->assigned_cpu_ != smp__fetch_cpu_id())
                smp__send_ipi(curr->task_->assigned_cpu_, 0xFD);
            break;
        }
        curr = curr->next_;
    }
    spin_unlock_irqrestore(&wq->lock__, flags);
}
void wq__wake_all(struct wait_queue *wq)
{
    if (!wq)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&wq->lock__, &flags);
    struct wait_queue_entry *curr = wq->head_;
    while (curr)
    {
        if (curr->task_ && (curr->task_->state_ == _task_waiting || curr->task_->state_ == _task_sleeping))
        {
            curr->task_->state_ = _task_running;
            if (curr->task_->assigned_cpu_ != smp__fetch_cpu_id())
                smp__send_ipi(curr->task_->assigned_cpu_, 0xFD);
        }
        curr = curr->next_;
    }
    spin_unlock_irqrestore(&wq->lock__, flags);
}

// end