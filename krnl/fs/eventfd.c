// eventfd.c
// last updated: 23/12/2026
#include "syscalls/syscall.h"
#include "core/lock.h"
#include "core/task.h"
#include "core/wait.h"
#include "dlib/string.h"
#include "fs/vfs.h"
#include "mm/heap.h"
#include "posix/errno.h"
#define EFD_SEMAPHORE 0x00001U
#define EFD_NONBLOCK 0x00800U
#define EFD_CLOEXEC 0x80000U
#define EFD_MAX_COUNT 0xFFFFFFFFFFFFFFFEULL
#define EFD_POLLIN 0x0001U
#define EFD_POLLOUT 0x0004U
struct eventfd_obj
{
    smp_spinlock_t lock__;
    u64 count_;
    bool is_semaphore_;
    struct wait_queue r_wq_;
    struct wait_queue w_wq_;
};
static int eventfd__read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_)
        return -err_badf;
    if (sz < sizeof(u64) || !buf)
        return -err_inval;
    struct eventfd_obj *ev = (struct eventfd_obj *)node->ptr_;
    bool is_nb = (node->flags_ & O_NONBLOCK) != 0;
    irq_flags_t flags;
    spin_lock_irqsave(&ev->lock__, &flags);
    while (ev->count_ == 0)
    {
        if (is_nb)
        {
            spin_unlock_irqrestore(&ev->lock__, flags);
            return -err_again;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&ev->lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&ev->r_wq_, &ev->lock__, &flags);
    }
    u64 out_val = ev->is_semaphore_ ? 1ULL : ev->count_;
    ev->count_ = ev->is_semaphore_ ? (ev->count_ - 1ULL) : 0ULL;
    wq__wake_all(&ev->w_wq_);
    spin_unlock_irqrestore(&ev->lock__, flags);
    poll__notify();
    memcpy(buf, &out_val, sizeof(u64));
    return (int)sizeof(u64);
}
static int eventfd__write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_)
        return -err_badf;
    if (sz < sizeof(u64) || !buf)
        return -err_inval;
    u64 add = 0;
    memcpy(&add, buf, sizeof(u64));
    if (add == 0xFFFFFFFFFFFFFFFFULL)
        return -err_inval;
    struct eventfd_obj *ev = (struct eventfd_obj *)node->ptr_;
    bool is_nb = (node->flags_ & O_NONBLOCK) != 0;
    irq_flags_t flags;
    spin_lock_irqsave(&ev->lock__, &flags);
    while (add > (EFD_MAX_COUNT - ev->count_))
    {
        if (is_nb)
        {
            spin_unlock_irqrestore(&ev->lock__, flags);
            return -err_again;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&ev->lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&ev->w_wq_, &ev->lock__, &flags);
    }
    ev->count_ += add;
    if (ev->count_ > 0)
        wq__wake_all(&ev->r_wq_);
    spin_unlock_irqrestore(&ev->lock__, flags);
    poll__notify();
    return (int)sizeof(u64);
}
static u32 eventfd__poll(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return 0;
    struct eventfd_obj *ev = (struct eventfd_obj *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&ev->lock__, &flags);
    u64 cnt = ev->count_;
    spin_unlock_irqrestore(&ev->lock__, flags);
    u32 rev = 0;
    if (cnt > 0)
        rev |= EFD_POLLIN;
    if (cnt < EFD_MAX_COUNT)
        rev |= EFD_POLLOUT;
    return rev;
}
static void eventfd__close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct eventfd_obj *ev = (struct eventfd_obj *)node->ptr_;
    node->ptr_ = 0;
    mfree_kern(ev);
}
u64 sys_eventfd_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u32 initval = (u32)arg1;
    u32 eflags = (u32)arg2;
    if (eflags & ~(EFD_SEMAPHORE | EFD_NONBLOCK | EFD_CLOEXEC))
        return (u64)-err_inval;
    struct eventfd_obj *ev = (struct eventfd_obj *)malloc_kern(sizeof(struct eventfd_obj));
    if (!ev)
        return (u64)-err_nomem;
    memset(ev, 0, sizeof(*ev));
    ev->lock__ = SMP_SPINLOCK_INIT;
    ev->count_ = (u64)initval;
    ev->is_semaphore_ = (eflags & EFD_SEMAPHORE) != 0;
    wq__init(&ev->r_wq_);
    wq__init(&ev->w_wq_);
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
    {
        mfree_kern(ev);
        return (u64)-err_nomem;
    }
    memset(node, 0, sizeof(*node));
    strcpy(node->name_, "eventfd");
    node->flags_ = O_RDWR | ((eflags & EFD_NONBLOCK) ? O_NONBLOCK : 0U);
    node->mode_ = 0100600U;
    node->uid_ = cur_task ? (u32)cur_task->euid_ : 0U;
    node->gid_ = cur_task ? (u32)cur_task->egid_ : 0U;
    node->read_ = eventfd__read;
    node->write_ = eventfd__write;
    node->poll_ = eventfd__poll;
    node->close_ = eventfd__close;
    node->refcount_ = 1;
    node->ptr_ = ev;
    u8 fd_flag = (eflags & EFD_CLOEXEC) ? FD_CLOEXEC : 0;
    int fd = vfs__install_fd(node, fd_flag);
    if (fd < 0)
    {
        mfree_kern(ev);
        mfree_kern(node);
        return (u64)fd;
    }
    return (u64)fd;
}

// end