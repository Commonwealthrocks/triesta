// pipe.c
// last updated: 23/12/2026
#include "pipe.h"
#include "posix/errno.h"
#include "core/lock.h"
#include "core/task.h"
#include "core/wait.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "tin/tin_obj.h"
#define PIPE_BUF_SIZE 65536
#define PIPE_ATOMIC_MAX 4096
struct pipe_buf
{
    smp_spinlock_t lock__;
    u8 data_[PIPE_BUF_SIZE];
    int head_;
    int tail_;
    int cnt_;
    int readers_;
    int writers_;
    int refcnt_;
    struct wait_queue read_wait_;
    struct wait_queue write_wait_;
};
static void pipe_put_locked(struct pipe_buf *p, irq_flags_t flags)
{
    p->refcnt_--;
    bool should_free = (p->refcnt_ <= 0);
    spin_unlock_irqrestore(&p->lock__, flags);
    if (should_free)
        mfree_kern(p);
}
static int pipe__read(struct vfs_node *node, u64 off, u32 sz, u8 *out_buf)
{
    (void)off;
    if (!node || !node->ptr_ || !out_buf || sz == 0)
        return 0;
    struct pipe_buf *p = (struct pipe_buf *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&p->lock__, &flags);
    p->refcnt_++;
    while (p->cnt_ == 0)
    {
        if (p->writers_ == 0)
        {
            pipe_put_locked(p, flags);
            return 0;
        }
        if (node->flags_ & O_NONBLOCK)
        {
            pipe_put_locked(p, flags);
            return -err_again;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            pipe_put_locked(p, flags);
            return -err_intr;
        }
        if (cur_task && cur_task->state_ == _task_dead)
        {
            pipe_put_locked(p, flags);
            return -err_perm;
        }
        wq__sleep_unlock(&p->read_wait_, &p->lock__, &flags);
        if (cur_task && cur_task->state_ == _task_dead)
        {
            pipe_put_locked(p, flags);
            return -err_perm;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            pipe_put_locked(p, flags);
            return -err_intr;
        }
    }
    int want = (sz > (u32)PIPE_BUF_SIZE) ? PIPE_BUF_SIZE : (int)sz;
    int take = (p->cnt_ < want) ? p->cnt_ : want;
    int first = PIPE_BUF_SIZE - p->tail_;
    if (first > take)
        first = take;
    memcpy(out_buf, p->data_ + p->tail_, (usize)first);
    int second = take - first;
    if (second > 0)
        memcpy(out_buf + first, p->data_, (usize)second);
    p->tail_ = (p->tail_ + take) & (PIPE_BUF_SIZE - 1);
    p->cnt_ -= take;
    if (p->write_wait_.head_)
        wq__wake_all(&p->write_wait_);
    pipe_put_locked(p, flags);
    if (take > 0)
    {
        poll__notify();
        tin_wait__pulse(0);
    }
    return take;
}
static int pipe__write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)off;
    if (!node || !node->ptr_ || !buf || sz == 0)
        return 0;
    if (sz > 0x7FFFFFFFU)
        return -err_inval;
    struct pipe_buf *p = (struct pipe_buf *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&p->lock__, &flags);
    p->refcnt_++;
    if (p->readers_ == 0)
    {
        pipe_put_locked(p, flags);
        return -err_pipe;
    }
    int total = (int)sz;
    int written = 0;
    int min_need = (total <= PIPE_ATOMIC_MAX) ? total : 1;
    while (written < total)
    {
        int need = (written == 0) ? min_need : 1;
        while ((PIPE_BUF_SIZE - p->cnt_) < need)
        {
            if (p->readers_ == 0)
            {
                pipe_put_locked(p, flags);
                return written > 0 ? written : -err_pipe;
            }
            if (node->flags_ & O_NONBLOCK)
            {
                pipe_put_locked(p, flags);
                return written > 0 ? written : -err_again;
            }
            if (cur_task && task__pending_unblocked(cur_task))
            {
                pipe_put_locked(p, flags);
                return written > 0 ? written : -err_intr;
            }
            if (cur_task && cur_task->state_ == _task_dead)
            {
                pipe_put_locked(p, flags);
                return written > 0 ? written : -err_perm;
            }
            if (p->read_wait_.head_)
                wq__wake_all(&p->read_wait_);
            wq__sleep_unlock(&p->write_wait_, &p->lock__, &flags);
            if (cur_task && cur_task->state_ == _task_dead)
            {
                pipe_put_locked(p, flags);
                return written > 0 ? written : -err_perm;
            }
            if (cur_task && task__pending_unblocked(cur_task))
            {
                pipe_put_locked(p, flags);
                return written > 0 ? written : -err_intr;
            }
        }
        int space = PIPE_BUF_SIZE - p->cnt_;
        int rem = total - written;
        int put = (rem < space) ? rem : space;
        int first = PIPE_BUF_SIZE - p->head_;
        if (first > put)
            first = put;
        memcpy(p->data_ + p->head_, buf + written, (usize)first);
        int second = put - first;
        if (second > 0)
            memcpy(p->data_, buf + written + first, (usize)second);
        p->head_ = (p->head_ + put) & (PIPE_BUF_SIZE - 1);
        p->cnt_ += put;
        written += put;
        if (p->read_wait_.head_)
            wq__wake_all(&p->read_wait_);
    }
    pipe_put_locked(p, flags);
    if (written > 0)
    {
        poll__notify();
        tin_wait__pulse(0);
    }
    return written;
}
static void pipe__read_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct pipe_buf *p = (struct pipe_buf *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&p->lock__, &flags);
    p->readers_--;
    wq__wake_all(&p->write_wait_);
    pipe_put_locked(p, flags);
    poll__notify();
    tin_wait__pulse(0);
}
static void pipe__write_close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct pipe_buf *p = (struct pipe_buf *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&p->lock__, &flags);
    p->writers_--;
    wq__wake_all(&p->read_wait_);
    pipe_put_locked(p, flags);
    poll__notify();
    tin_wait__pulse(0);
}
int mk_pipe_flags(int out_fds[2], int pipe_flags)
{
    if (!out_fds)
        return -err_inval;
    if ((pipe_flags & ~(O_CLOEXEC | O_NONBLOCK)) != 0)
        return -err_inval;
    u32 nb_flag = (pipe_flags & O_NONBLOCK) ? (u32)O_NONBLOCK : 0U;
    u8 cloexec_flag = (pipe_flags & O_CLOEXEC) ? (u8)FD_CLOEXEC : 0;
    struct pipe_buf *p = (struct pipe_buf *)malloc_kern(sizeof(struct pipe_buf));
    if (!p)
        return -err_nomem;
    memset(p, 0, sizeof(struct pipe_buf));
    p->lock__ = SMP_SPINLOCK_INIT;
    p->readers_ = 1;
    p->writers_ = 1;
    p->refcnt_ = 2;
    wq__init(&p->read_wait_);
    wq__init(&p->write_wait_);
    struct vfs_node *r_node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!r_node)
    {
        mfree_kern(p);
        return -err_nomem;
    }
    memset(r_node, 0, sizeof(struct vfs_node));
    strcpy(r_node->name_, "pipe:[read]");
    r_node->flags_ = O_RDONLY | nb_flag;
    r_node->mode_ = 0010600;
    r_node->read_ = pipe__read;
    r_node->write_ = 0;
    r_node->close_ = pipe__read_close;
    r_node->ptr_ = p;
    struct vfs_node *w_node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!w_node)
    {
        mfree_kern(r_node);
        mfree_kern(p);
        return -err_nomem;
    }
    memset(w_node, 0, sizeof(struct vfs_node));
    strcpy(w_node->name_, "pipe:[write]");
    w_node->flags_ = O_WRONLY | nb_flag;
    w_node->mode_ = 0010600;
    w_node->read_ = 0;
    w_node->write_ = pipe__write;
    w_node->close_ = pipe__write_close;
    w_node->ptr_ = p;
    int r_fd = vfs__install_fd(r_node, cloexec_flag);
    if (r_fd < 0)
    {
        mfree_kern(w_node);
        mfree_kern(r_node);
        mfree_kern(p);
        return r_fd;
    }
    int w_fd = vfs__install_fd(w_node, cloexec_flag);
    if (w_fd < 0)
    {
        pipe__write_close(w_node);
        mfree_kern(w_node);
        vfs__close(r_fd);
        return w_fd;
    }
    out_fds[0] = r_fd;
    out_fds[1] = w_fd;
    return 0;
}
int mk_pipe(int out_fds[2])
{
    return mk_pipe_flags(out_fds, 0);
}
int mk_pipe_nodes(struct vfs_node **out_r, struct vfs_node **out_w)
{
    if (!out_r || !out_w)
        return -err_inval;
    *out_r = 0;
    *out_w = 0;
    struct pipe_buf *p = (struct pipe_buf *)malloc_kern(sizeof(struct pipe_buf));
    if (!p)
        return -err_nomem;
    memset(p, 0, sizeof(struct pipe_buf));
    p->readers_ = 1;
    p->writers_ = 1;
    p->refcnt_ = 2;
    wq__init(&p->read_wait_);
    wq__init(&p->write_wait_);
    struct vfs_node *r_node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!r_node)
    {
        mfree_kern(p);
        return -err_nomem;
    }
    memset(r_node, 0, sizeof(struct vfs_node));
    strcpy(r_node->name_, "pipe:[read]");
    r_node->flags_ = O_RDONLY;
    r_node->mode_ = 0010600;
    r_node->refcount_ = 1;
    r_node->read_ = pipe__read;
    r_node->write_ = 0;
    r_node->close_ = pipe__read_close;
    r_node->ptr_ = p;
    struct vfs_node *w_node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!w_node)
    {
        mfree_kern(r_node);
        mfree_kern(p);
        return -err_nomem;
    }
    memset(w_node, 0, sizeof(struct vfs_node));
    strcpy(w_node->name_, "pipe:[write]");
    w_node->flags_ = O_WRONLY;
    w_node->mode_ = 0010600;
    w_node->refcount_ = 1;
    w_node->read_ = 0;
    w_node->write_ = pipe__write;
    w_node->close_ = pipe__write_close;
    w_node->ptr_ = p;
    *out_r = r_node;
    *out_w = w_node;
    return 0;
}
bool is_pipe_node(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return false;
    return (node->read_ == pipe__read || node->write_ == pipe__write);
}
int pipe__poll_events(struct vfs_node *node, i16 events)
{
    if (!node || !node->ptr_)
        return 0;
    struct pipe_buf *p = (struct pipe_buf *)node->ptr_;
    irq_flags_t flags;
    spin_lock_irqsave(&p->lock__, &flags);
    int rev = 0;
    if (node->read_ == pipe__read)
    {
        if (p->cnt_ > 0 && (events & 0x0001))
            rev |= 0x0001;
        if (p->writers_ == 0)
            rev |= 0x0010;
    }
    if (node->write_ == pipe__write)
    {
        if (p->readers_ == 0)
            rev |= 0x0008;
        else if (p->cnt_ < PIPE_BUF_SIZE && (events & 0x0004))
            rev |= 0x0004;
    }
    spin_unlock_irqrestore(&p->lock__, flags);
    return rev;
}
bool has_pipe_data(struct vfs_node *node)
{
    if (!node || node->read_ != pipe__read || !node->ptr_)
        return false;
    struct pipe_buf *p = (struct pipe_buf *)node->ptr_;
    return (p->cnt_ > 0 || p->writers_ == 0);
}
bool can_pipe_write(struct vfs_node *node)
{
    if (!node || node->write_ != pipe__write || !node->ptr_)
        return false;
    struct pipe_buf *p = (struct pipe_buf *)node->ptr_;
    return (p->readers_ == 0 || p->cnt_ < PIPE_BUF_SIZE);
}

// end