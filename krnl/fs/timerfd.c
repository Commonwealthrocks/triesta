// timerfd.c
// last updated: 23/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "arch/tsc.h"
#include "core/lock.h"
#include "core/task.h"
#include "core/wait.h"
#include "dlib/string.h"
#include "fs/vfs.h"
#include "mm/heap.h"
#include "posix/errno.h"
#define TFD_NONBLOCK 0x00800U
#define TFD_CLOEXEC 0x80000U
#define TFD_TIMER_ABSTIME 1U
#define TFD_POLLIN 0x0001U
#define TFD_CLOCK_REALTIME 0
#define TFD_CLOCK_MONOTONIC 1
extern volatile u64 timer_ticks__;
extern u64 sys_time__fetch_boot_epoch_secs(void);
struct ktimespec
{
    i64 tv_sec_;
    i64 tv_nsec_;
};
struct kitimerspec
{
    struct ktimespec it_interval_;
    struct ktimespec it_value_;
};
struct timerfd_obj
{
    smp_spinlock_t lock__;
    int clockid_;
    bool is_armed_;
    u64 expire_ns_;
    u64 interval_ns_;
    struct wait_queue wq_;
};
static u64 timerfd__now_ns(int clockid)
{
    u64 mono = tsc__fetch_ns();
    if (mono == 0)
        mono = timer_ticks__ * 4000000ULL;
    if (clockid == TFD_CLOCK_MONOTONIC)
        return mono;
    return sys_time__fetch_boot_epoch_secs() * 1000000000ULL + mono;
}
static bool is_valid_timespec(const struct ktimespec *ts)
{
    if (!ts)
        return false;
    if (ts->tv_sec_ < 0 || ts->tv_nsec_ < 0 || ts->tv_nsec_ >= 1000000000LL)
        return false;
    return true;
}
static u64 timespec_to_ns(const struct ktimespec *ts)
{
    if ((u64)ts->tv_sec_ > (0xFFFFFFFFFFFFFFFFULL - (u64)ts->tv_nsec_) / 1000000000ULL)
        return 0xFFFFFFFFFFFFFFFFULL;
    return (u64)ts->tv_sec_ * 1000000000ULL + (u64)ts->tv_nsec_;
}
static void ns_to_timespec(u64 ns, struct ktimespec *out_ts)
{
    out_ts->tv_sec_ = (i64)(ns / 1000000000ULL);
    out_ts->tv_nsec_ = (i64)(ns % 1000000000ULL);
}
static u64 timerfd__expirations_locked(struct timerfd_obj *t, u64 now_ns, bool is_consume)
{
    if (!t->is_armed_ || now_ns < t->expire_ns_)
        return 0;
    u64 count = 1ULL;
    if (t->interval_ns_ > 0)
    {
        u64 extra = (now_ns - t->expire_ns_) / t->interval_ns_;
        count += extra;
        if (is_consume)
        {
            u64 step = 0;
            u64 next_exp = 0;
            if (__builtin_mul_overflow(count, t->interval_ns_, &step) || __builtin_add_overflow(t->expire_ns_, step, &next_exp))
                t->expire_ns_ = ~0ULL;
            else
                t->expire_ns_ = next_exp;
        }
    }
    else if (is_consume)
    {
        t->is_armed_ = false;
        t->expire_ns_ = 0;
    }
    return count;
}
static int timerfd__read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_)
        return -err_badf;
    if (sz < sizeof(u64) || !buf)
        return -err_inval;
    struct timerfd_obj *t = (struct timerfd_obj *)node->ptr_;
    bool is_nb = (node->flags_ & O_NONBLOCK) != 0;
    irq_flags_t flags;
    spin_lock_irqsave(&t->lock__, &flags);
    for (;;)
    {
        u64 now = timerfd__now_ns(t->clockid_);
        u64 exp = timerfd__expirations_locked(t, now, true);
        if (exp > 0)
        {
            spin_unlock_irqrestore(&t->lock__, flags);
            memcpy(buf, &exp, sizeof(u64));
            return (int)sizeof(u64);
        }
        if (is_nb)
        {
            spin_unlock_irqrestore(&t->lock__, flags);
            return -err_again;
        }
        if (cur_task && (cur_task->state_ == _task_dead || task__pending_unblocked(cur_task)))
        {
            spin_unlock_irqrestore(&t->lock__, flags);
            return -err_intr;
        }
        if (!t->is_armed_)
        {
            wq__sleep_unlock(&t->wq_, &t->lock__, &flags);
            continue;
        }
        u64 rem_ns = t->expire_ns_ - now;
        u64 rem_ticks = (rem_ns / 4000000ULL) + ((rem_ns % 4000000ULL) ? 1ULL : 0ULL);
        if (rem_ticks == 0)
            rem_ticks = 1ULL;
        u64 wake_tick = timer_ticks__ + rem_ticks;
        wq__sleep_unlock_timeout(&t->wq_, &t->lock__, &flags, wake_tick);
    }
}
static u32 timerfd__poll(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return 0;
    struct timerfd_obj *t = (struct timerfd_obj *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&t->lock__, &flags);
    u64 exp = timerfd__expirations_locked(t, timerfd__now_ns(t->clockid_), false);
    spin_unlock_irqrestore(&t->lock__, flags);
    return (exp > 0) ? TFD_POLLIN : 0U;
}
static void timerfd__close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct timerfd_obj *t = (struct timerfd_obj *)node->ptr_;
    node->ptr_ = 0;
    mfree_kern(t);
}
static bool is_timerfd_node(const struct vfs_node *node)
{
    return (node && node->close_ == timerfd__close && node->ptr_ != 0);
}
u64 timerfd__next_wake_tick(struct vfs_node *node)
{
    if (!is_timerfd_node(node))
        return 0;
    struct timerfd_obj *t = (struct timerfd_obj *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&t->lock__, &flags);
    if (!t->is_armed_)
    {
        spin_unlock_irqrestore(&t->lock__, flags);
        return 0;
    }
    u64 now = timerfd__now_ns(t->clockid_);
    u64 rem_ns = (t->expire_ns_ > now) ? (t->expire_ns_ - now) : 0ULL;
    spin_unlock_irqrestore(&t->lock__, flags);
    if (rem_ns == 0)
        return timer_ticks__ + 1ULL;
    u64 rem_ticks = (rem_ns / 4000000ULL) + ((rem_ns % 4000000ULL) ? 1ULL : 0ULL);
    if (rem_ticks == 0)
        rem_ticks = 1ULL;
    return timer_ticks__ + rem_ticks;
}
u64 sys_timerfd_create_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int clockid = (int)arg1;
    u32 tflags = (u32)arg2;
    if (clockid != TFD_CLOCK_REALTIME && clockid != TFD_CLOCK_MONOTONIC)
        return (u64)-err_inval;
    if (tflags & ~(TFD_NONBLOCK | TFD_CLOEXEC))
        return (u64)-err_inval;
    struct timerfd_obj *t = (struct timerfd_obj *)malloc_kern(sizeof(struct timerfd_obj));
    if (!t)
        return (u64)-err_nomem;
    memset(t, 0, sizeof(*t));
    t->lock__ = SMP_SPINLOCK_INIT;
    t->clockid_ = clockid;
    wq__init(&t->wq_);
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
    {
        mfree_kern(t);
        return (u64)-err_nomem;
    }
    memset(node, 0, sizeof(*node));
    strcpy(node->name_, "timerfd");
    node->flags_ = O_RDONLY | ((tflags & TFD_NONBLOCK) ? O_NONBLOCK : 0U);
    node->mode_ = 0100600U;
    node->uid_ = cur_task ? (u32)cur_task->euid_ : 0U;
    node->gid_ = cur_task ? (u32)cur_task->egid_ : 0U;
    node->read_ = timerfd__read;
    node->poll_ = timerfd__poll;
    node->close_ = timerfd__close;
    node->refcount_ = 1;
    node->ptr_ = t;
    u8 fd_flag = (tflags & TFD_CLOEXEC) ? FD_CLOEXEC : 0;
    int fd = vfs__install_fd(node, fd_flag);
    if (fd < 0)
    {
        mfree_kern(t);
        mfree_kern(node);
        return (u64)fd;
    }
    return (u64)fd;
}
u64 sys_timerfd_settime_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    u32 tflags = (u32)arg2;
    if (tflags & ~TFD_TIMER_ABSTIME)
        return (u64)-err_inval;
    struct sys_timerfd_settime_args kargs;
    if (!arg3 || uaccess__from_user(&kargs, (const void *)arg3, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (!kargs.new_val_)
        return (u64)-err_fault;
    struct kitimerspec nval;
    if (uaccess__from_user(&nval, kargs.new_val_, sizeof(nval)) != 0)
        return (u64)-err_fault;
    if (!is_valid_timespec(&nval.it_value_) || !is_valid_timespec(&nval.it_interval_))
        return (u64)-err_inval;
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return (u64)-err_badf;
    if (!is_timerfd_node(node))
    {
        vfs__rel_node(node);
        return (u64)-err_inval;
    }
    struct timerfd_obj *t = (struct timerfd_obj *)node->ptr_;
    struct kitimerspec oval;
    memset(&oval, 0, sizeof(oval));
    irq_flags_t flags;
    spin_lock_irqsave(&t->lock__, &flags);
    u64 now = timerfd__now_ns(t->clockid_);
    if (t->is_armed_)
    {
        u64 rem = (t->expire_ns_ > now) ? (t->expire_ns_ - now) : 0ULL;
        ns_to_timespec(rem, &oval.it_value_);
        ns_to_timespec(t->interval_ns_, &oval.it_interval_);
    }
    u64 val_ns = timespec_to_ns(&nval.it_value_);
    u64 int_ns = timespec_to_ns(&nval.it_interval_);
    if (val_ns == 0)
    {
        t->is_armed_ = false;
        t->expire_ns_ = 0;
        t->interval_ns_ = 0;
    }
    else
    {
        t->is_armed_ = true;
        t->expire_ns_ = (tflags & TFD_TIMER_ABSTIME) ? val_ns : ((val_ns > (~0ULL - now)) ? ~0ULL : (now + val_ns));
        t->interval_ns_ = int_ns;
    }
    wq__wake_all(&t->wq_);
    spin_unlock_irqrestore(&t->lock__, flags);
    poll__notify();
    vfs__rel_node(node);
    if (kargs.old_val_ && uaccess__to_user(kargs.old_val_, &oval, sizeof(oval)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_timerfd_gettime_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int fd = (int)arg1;
    void *out_curr = (void *)arg2;
    if (!out_curr)
        return (u64)-err_fault;
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return (u64)-err_badf;
    if (!is_timerfd_node(node))
    {
        vfs__rel_node(node);
        return (u64)-err_inval;
    }
    struct timerfd_obj *t = (struct timerfd_obj *)node->ptr_;
    struct kitimerspec cur;
    memset(&cur, 0, sizeof(cur));
    irq_flags_t flags;
    spin_lock_irqsave(&t->lock__, &flags);
    u64 now = timerfd__now_ns(t->clockid_);
    if (t->is_armed_)
    {
        u64 rem = (t->expire_ns_ > now) ? (t->expire_ns_ - now) : 0ULL;
        ns_to_timespec(rem, &cur.it_value_);
        ns_to_timespec(t->interval_ns_, &cur.it_interval_);
    }
    spin_unlock_irqrestore(&t->lock__, flags);
    vfs__rel_node(node);
    if (uaccess__to_user(out_curr, &cur, sizeof(cur)) != 0)
        return (u64)-err_fault;
    return 0;
}

// end