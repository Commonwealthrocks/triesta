// wait.c
// last updated: 26/12/2026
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
void wq__sleep_seq(struct wait_queue *wq, volatile u64 *seq_ptr, u64 seen_seq, bool has_timeout, u64 wake_tick)
{
    if (!wq || !seq_ptr || !cur_task || cur_task->state_ == _task_dead)
        return;
    if (has_timeout && timer_ticks__ >= wake_tick)
        return;
    struct wait_queue_entry entry;
    entry.task_ = cur_task;
    entry.next_ = 0;
    irq_flags_t local_flags = irq_save();
    smp__lock(&wq->lock__);
    entry.next_ = wq->head_;
    wq->head_ = &entry;
    int wait_state = has_timeout ? _task_sleeping : _task_waiting;
    if (has_timeout)
        cur_task->wake_tick_ = wake_tick;
    cur_task->state_ = wait_state;
    __asm__ __volatile__("mfence" ::: "memory");
    if (has_timeout)
        sched__arm_sleep_tick(wake_tick);
    if (__atomic_load_n(seq_ptr, __ATOMIC_ACQUIRE) != seen_seq || task__pending_unblocked(cur_task) != 0 || (has_timeout && timer_ticks__ >= wake_tick))
        cur_task->state_ = _task_running;
    smp__unlock(&wq->lock__);
    while (cur_task->state_ == wait_state)
    {
        if (__atomic_load_n(seq_ptr, __ATOMIC_ACQUIRE) != seen_seq || task__pending_unblocked(cur_task) != 0 || (has_timeout && timer_ticks__ >= wake_tick))
        {
            cur_task->state_ = _task_running;
            break;
        }
        smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
        __asm__ __volatile__("sti\n\thlt\n\tcli");
    }
    smp__lock(&wq->lock__);
    struct wait_queue_entry **pp = &wq->head_;
    while (*pp)
    {
        if (*pp == &entry)
        {
            *pp = entry.next_;
            break;
        }
        pp = &(*pp)->next_;
    }
    smp__unlock(&wq->lock__);
    irq_restore(local_flags);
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
void kmutex__init(struct kmutex *m)
{
    if (!m)
        return;
    m->state_ = 0;
    wq__init(&m->wq_);
}
void kmutex__lock(struct kmutex *m)
{
    if (!m)
        return;
    u32 exp = 0;
    if (__atomic_compare_exchange_n(&m->state_, &exp, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return;
    irq_flags_t rflags = 0;
    __asm__ __volatile__("pushfq; popq %0" : "=r"(rflags));
    if (!cur_task || (rflags & 0x200ULL) == 0)
    {
        for (;;)
        {
            exp = 0;
            if (__atomic_compare_exchange_n(&m->state_, &exp, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return;
            __asm__ __volatile__("pause" ::: "memory");
        }
    }
    for (int spin = 0; spin < 64; spin++)
    {
        if (__atomic_load_n(&m->state_, __ATOMIC_RELAXED) == 0)
        {
            exp = 0;
            if (__atomic_compare_exchange_n(&m->state_, &exp, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return;
        }
        __asm__ __volatile__("pause" ::: "memory");
    }
    struct wait_queue_entry entry;
    entry.task_ = cur_task;
    entry.next_ = 0;
    for (;;)
    {
        u32 prev = __atomic_exchange_n(&m->state_, 2U, __ATOMIC_ACQUIRE);
        if (prev == 0)
            return;
        irq_flags_t lf = irq_save();
        smp__lock(&m->wq_.lock__);
        entry.next_ = m->wq_.head_;
        m->wq_.head_ = &entry;
        if (__atomic_load_n(&m->state_, __ATOMIC_ACQUIRE) != 0)
        {
            cur_task->state_ = _task_waiting;
            __asm__ __volatile__("mfence" ::: "memory");
        }
        smp__unlock(&m->wq_.lock__);
        while (cur_task->state_ == _task_waiting)
        {
            if (__atomic_load_n(&m->state_, __ATOMIC_ACQUIRE) == 0)
            {
                cur_task->state_ = _task_running;
                break;
            }
            smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
            __asm__ __volatile__("sti\n\thlt\n\tcli");
        }
        smp__lock(&m->wq_.lock__);
        struct wait_queue_entry **pp = &m->wq_.head_;
        while (*pp)
        {
            if (*pp == &entry)
            {
                *pp = entry.next_;
                break;
            }
            pp = &(*pp)->next_;
        }
        smp__unlock(&m->wq_.lock__);
        irq_restore(lf);
    }
}
bool kmutex__trylock(struct kmutex *m)
{
    if (!m)
        return false;
    u32 exp = 0;
    return __atomic_compare_exchange_n(&m->state_, &exp, 1U, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
void kmutex__unlock(struct kmutex *m)
{
    if (!m)
        return;
    if (__atomic_exchange_n(&m->state_, 0U, __ATOMIC_RELEASE) == 2U)
        wq__wake_all(&m->wq_);
}

// end