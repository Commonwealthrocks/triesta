// wait.c
// last updated: 24/11/2026
#include "wait.h"
#include "core/lock.h"
void wq__init(struct wait_queue *wq)
{
    if (!wq)
        return;
    wq->lock__ = SMP_SPINLOCK_INIT;
    wq->head_ = 0;
}
static void wq__sleep_common(struct wait_queue *wq, smp_spinlock_t *ext_lock, irq_flags_t *ext_flags)
{
    if (!wq || !cur_task)
        return;
    if (cur_task->state_ == _task_dead)
    {
        if (ext_lock && ext_flags)
            spin_unlock_irqrestore(ext_lock, *ext_flags);
        task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
    }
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
    cur_task->state_ = _task_waiting;
    __asm__ __volatile__("mfence" ::: "memory");
    if ((cur_task->pending_signals_ & ~cur_task->blocked_signals_) != 0)
        cur_task->state_ = _task_running;
    smp__unlock(&wq->lock__);
    while (cur_task->state_ == _task_waiting)
    {
        if ((cur_task->pending_signals_ & ~cur_task->blocked_signals_) != 0)
        {
            cur_task->state_ = _task_running;
            break;
        }
        if (ext_lock)
            smp__unlock(ext_lock);
        if (cur_task->state_ == _task_waiting &&
            (cur_task->pending_signals_ & ~cur_task->blocked_signals_) == 0)
            __asm__ __volatile__("sti\n\thlt\n\tcli");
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
    wq__sleep_common(wq, 0, 0);
}
void wq__sleep_unlock(struct wait_queue *wq, smp_spinlock_t *lock, irq_flags_t *flags)
{
    wq__sleep_common(wq, lock, flags);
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