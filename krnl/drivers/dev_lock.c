// dev_lock.c
// last updated: 17/11/2026
#include "drivers/dev_lock.h"
#include "core/task.h"
#include "posix/errno.h"
extern struct task *cur_task;
void dev_lock__init(struct dev_lock *lock)
{
    if (!lock)
        return;
    lock->meta_lock__ = SMP_SPINLOCK_INIT;
    lock->is_locked__ = 0;
    lock->owner_pid_ = -1;
    lock->rec_depth_ = 0;
    lock->saved_flags_ = 0;
}
int dev_lock__acq(struct dev_lock *lock)
{
    if (!lock)
        return -err_inval;
    irq_flags_t flags;
    int my_pid = cur_task ? cur_task->pid_ : 0;
    while (1)
    {
        spin_lock_irqsave(&lock->meta_lock__, &flags);
        if (lock->is_locked__ && lock->owner_pid_ == my_pid)
        {
            lock->rec_depth_++;
            spin_unlock_irqrestore(&lock->meta_lock__, flags);
            return 0;
        }
        if (!lock->is_locked__)
        {
            lock->is_locked__ = 1;
            lock->owner_pid_ = my_pid;
            lock->rec_depth_ = 1;
            lock->saved_flags_ = flags;
            smp__unlock(&lock->meta_lock__);
            return 0;
        }
        spin_unlock_irqrestore(&lock->meta_lock__, flags);
        __asm__ __volatile__("pause");
    }
}
int dev_lock__try_acq(struct dev_lock *lock)
{
    if (!lock)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&lock->meta_lock__, &flags);
    int my_pid = cur_task ? cur_task->pid_ : 0;
    if (lock->is_locked__ && lock->owner_pid_ == my_pid)
    {
        lock->rec_depth_++;
        spin_unlock_irqrestore(&lock->meta_lock__, flags);
        return 0;
    }
    if (!lock->is_locked__)
    {
        lock->is_locked__ = 1;
        lock->owner_pid_ = my_pid;
        lock->rec_depth_ = 1;
        lock->saved_flags_ = flags;
        smp__unlock(&lock->meta_lock__);
        return 0;
    }
    spin_unlock_irqrestore(&lock->meta_lock__, flags);
    return -err_busy;
}
void dev_lock__rel(struct dev_lock *lock)
{
    if (!lock)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&lock->meta_lock__, &flags);
    int my_pid = cur_task ? cur_task->pid_ : 0;
    if (!lock->is_locked__ || lock->owner_pid_ != my_pid)
    {
        spin_unlock_irqrestore(&lock->meta_lock__, flags);
        return;
    }
    if (lock->rec_depth_ > 1)
    {
        lock->rec_depth_--;
        spin_unlock_irqrestore(&lock->meta_lock__, flags);
        return;
    }
    irq_flags_t saved = lock->saved_flags_;
    lock->rec_depth_ = 0;
    lock->owner_pid_ = -1;
    lock->is_locked__ = 0;
    spin_unlock_irqrestore(&lock->meta_lock__, saved);
    (void)flags;
}
void dev_lock__force_unlock(struct dev_lock *lock, int pid)
{
    if (!lock)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&lock->meta_lock__, &flags);
    if (lock->is_locked__ && lock->owner_pid_ == pid)
    {
        lock->rec_depth_ = 0;
        lock->owner_pid_ = -1;
        lock->is_locked__ = 0;
    }
    spin_unlock_irqrestore(&lock->meta_lock__, flags);
}

// end