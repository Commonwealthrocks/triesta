// epoll.c
// last updated: 12/12/2026
#include "fs/epoll.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "core/lock.h"
#include "core/task.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "posix/errno.h"
#define EPOLL_CLOEXEC 0x80000U
#define EPOLL_CTL_ADD 1
#define EPOLL_CTL_DEL 2
#define EPOLL_CTL_MOD 3
#define EPOLLIN_BIT 0x0001U
#define EPOLLPRI_BIT 0x0002U
#define EPOLLOUT_BIT 0x0004U
#define EPOLLERR_BIT 0x0008U
#define EPOLLHUP_BIT 0x0010U
#define EPOLLRDHUP_BIT 0x2000U
#define EPOLLONESHOT_BIT (1U << 30)
#define EPOLLET_BIT (1U << 31)
#define EPOLL_MAX_ITEMS 128
#define EPOLL_MAX_DEPTH 4
extern volatile u64 timer_ticks__;
struct kepoll_event
{
    u32 events_;
    u64 data_;
} __attribute__((packed));
struct epoll_item
{
    int fd_;
    struct vfs_node *node_;
    u32 events_;
    u64 data_;
    u32 last_ready_;
    bool is_disabled_;
    struct epoll_item *next_;
};
struct epoll_obj
{
    struct epoll_item *items_;
    int item_cnt_;
    struct epoll_obj *next_global_;
};
struct epoll_snap
{
    struct epoll_item *item_;
    int fd_;
    struct vfs_node *node_;
    u32 events_;
    u64 data_;
};
static smp_spinlock_t epoll_lock__ = SMP_SPINLOCK_INIT;
static struct epoll_obj *epoll_list__ = 0;
static int epoll_poll_depth__ = 0;
static bool is_node_try_ref(struct vfs_node *node)
{
    if (!node)
        return false;
    int rc = __atomic_load_n(&node->refcount_, __ATOMIC_ACQUIRE);
    while (rc > 0)
    {
        if (__atomic_compare_exchange_n(&node->refcount_, &rc, rc + 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return true;
    }
    return false;
}
static int epoll__collect_events(struct epoll_obj *ep, struct kepoll_event *out_evs, int maxevents, bool is_consume)
{
    if (!ep || maxevents <= 0)
        return 0;
    struct epoll_snap snaps[EPOLL_MAX_ITEMS];
    int nsnaps = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&epoll_lock__, &flags);
    for (struct epoll_item *it = ep->items_; it && nsnaps < EPOLL_MAX_ITEMS; it = it->next_)
    {
        if (it->is_disabled_)
            continue;
        if (!is_node_try_ref(it->node_))
            continue;
        snaps[nsnaps].item_ = it;
        snaps[nsnaps].fd_ = it->fd_;
        snaps[nsnaps].node_ = it->node_;
        snaps[nsnaps].events_ = it->events_;
        snaps[nsnaps].data_ = it->data_;
        nsnaps++;
    }
    spin_unlock_irqrestore(&epoll_lock__, flags);
    if (nsnaps == 0)
        return 0;
    u32 raw_ready[EPOLL_MAX_ITEMS];
    for (int i = 0; i < nsnaps; i++)
    {
        u32 req = snaps[i].events_ & (EPOLLIN_BIT | EPOLLPRI_BIT | EPOLLOUT_BIT | EPOLLRDHUP_BIT);
        u32 rev = poll__eval_node(snaps[i].node_, snaps[i].fd_, req);
        if ((rev & EPOLLHUP_BIT) && (snaps[i].events_ & EPOLLRDHUP_BIT))
            rev |= EPOLLRDHUP_BIT;
        raw_ready[i] = rev & (req | EPOLLERR_BIT | EPOLLHUP_BIT);
    }
    int n_out = 0;
    spin_lock_irqsave(&epoll_lock__, &flags);
    for (int i = 0; i < nsnaps; i++)
    {
        struct epoll_item *match = 0;
        for (struct epoll_item *it = ep->items_; it; it = it->next_)
        {
            if (it == snaps[i].item_ && it->node_ == snaps[i].node_)
            {
                match = it;
                break;
            }
        }
        if (!match || match->is_disabled_)
            continue;
        u32 cur_r = raw_ready[i];
        bool is_et = (match->events_ & EPOLLET_BIT) != 0;
        bool is_ready = is_et ? ((cur_r & ~match->last_ready_) != 0) : (cur_r != 0);
        if (is_ready && n_out < maxevents)
        {
            if (is_consume)
                match->last_ready_ = cur_r;
            if (out_evs)
            {
                out_evs[n_out].events_ = cur_r;
                out_evs[n_out].data_ = match->data_;
            }
            n_out++;
            if (is_consume && (match->events_ & EPOLLONESHOT_BIT))
                match->is_disabled_ = true;
        }
        else if (!is_ready && is_consume)
        {
            match->last_ready_ = cur_r;
        }
    }
    spin_unlock_irqrestore(&epoll_lock__, flags);
    for (int i = 0; i < nsnaps; i++)
        vfs__rel_node(snaps[i].node_);
    return n_out;
}
static u32 epoll__poll(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return 0;
    int depth = __atomic_add_fetch(&epoll_poll_depth__, 1, __ATOMIC_ACQ_REL);
    u32 rev = 0;
    if (depth <= EPOLL_MAX_DEPTH)
    {
        struct epoll_obj *ep = (struct epoll_obj *)node->ptr_;
        if (epoll__collect_events(ep, 0, 1, false) > 0)
            rev = EPOLLIN_BIT;
    }
    __atomic_sub_fetch(&epoll_poll_depth__, 1, __ATOMIC_ACQ_REL);
    return rev;
}
static void epoll__close(struct vfs_node *node)
{
    if (!node || !node->ptr_)
        return;
    struct epoll_obj *ep = (struct epoll_obj *)node->ptr_;
    node->ptr_ = 0;
    struct epoll_item *items = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&epoll_lock__, &flags);
    struct epoll_obj **pp = &epoll_list__;
    while (*pp)
    {
        if (*pp == ep)
        {
            *pp = ep->next_global_;
            ep->next_global_ = 0;
            break;
        }
        pp = &(*pp)->next_global_;
    }
    items = ep->items_;
    ep->items_ = 0;
    ep->item_cnt_ = 0;
    spin_unlock_irqrestore(&epoll_lock__, flags);
    while (items)
    {
        struct epoll_item *nxt = items->next_;
        mfree_kern(items);
        items = nxt;
    }
    mfree_kern(ep);
}
static bool is_epoll_node(const struct vfs_node *node)
{
    return (node && node->close_ == epoll__close && node->ptr_ != 0);
}
void epoll__on_node_release(struct vfs_node *node)
{
    if (!node)
        return;
    struct epoll_item *dead = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&epoll_lock__, &flags);
    for (struct epoll_obj *ep = epoll_list__; ep; ep = ep->next_global_)
    {
        struct epoll_item **pp = &ep->items_;
        while (*pp)
        {
            struct epoll_item *cur = *pp;
            if (cur->node_ == node)
            {
                *pp = cur->next_;
                ep->item_cnt_--;
                cur->next_ = dead;
                dead = cur;
                continue;
            }
            pp = &cur->next_;
        }
    }
    spin_unlock_irqrestore(&epoll_lock__, flags);
    while (dead)
    {
        struct epoll_item *nxt = dead->next_;
        mfree_kern(dead);
        dead = nxt;
    }
}
u64 sys_epoll_create_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    u32 eflags = (u32)arg1;
    if (eflags & ~EPOLL_CLOEXEC)
        return (u64)-err_inval;
    struct epoll_obj *ep = (struct epoll_obj *)malloc_kern(sizeof(struct epoll_obj));
    if (!ep)
        return (u64)-err_nomem;
    memset(ep, 0, sizeof(*ep));
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
    {
        mfree_kern(ep);
        return (u64)-err_nomem;
    }
    memset(node, 0, sizeof(*node));
    strcpy(node->name_, "epoll");
    node->flags_ = O_RDWR;
    node->mode_ = 0100600U;
    node->uid_ = cur_task ? (u32)cur_task->euid_ : 0U;
    node->gid_ = cur_task ? (u32)cur_task->egid_ : 0U;
    node->poll_ = epoll__poll;
    node->close_ = epoll__close;
    node->refcount_ = 1;
    node->ptr_ = ep;
    irq_flags_t flags;
    spin_lock_irqsave(&epoll_lock__, &flags);
    ep->next_global_ = epoll_list__;
    epoll_list__ = ep;
    spin_unlock_irqrestore(&epoll_lock__, flags);
    u8 fd_flag = (eflags & EPOLL_CLOEXEC) ? FD_CLOEXEC : 0;
    int fd = vfs__install_fd(node, fd_flag);
    if (fd < 0)
    {
        epoll__close(node);
        mfree_kern(node);
        return (u64)fd;
    }
    return (u64)fd;
}
u64 sys_epoll_ctl_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_epoll_ctl_args kargs;
    if (!arg1 || uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (kargs.epfd_ == kargs.fd_)
        return (u64)-err_inval;
    struct vfs_node *ep_node = vfs__get_fd(kargs.epfd_);
    if (!ep_node)
        return (u64)-err_badf;
    if (!is_epoll_node(ep_node))
    {
        vfs__rel_node(ep_node);
        return (u64)-err_inval;
    }
    struct vfs_node *t_node = vfs__get_fd(kargs.fd_);
    if (!t_node)
    {
        vfs__rel_node(ep_node);
        return (u64)-err_badf;
    }
    struct epoll_obj *ep = (struct epoll_obj *)ep_node->ptr_;
    int rc = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&epoll_lock__, &flags);
    struct epoll_item **pp = &ep->items_;
    struct epoll_item *found = 0;
    while (*pp)
    {
        if ((*pp)->fd_ == kargs.fd_ && (*pp)->node_ == t_node)
        {
            found = *pp;
            break;
        }
        pp = &(*pp)->next_;
    }
    if (kargs.op_ == EPOLL_CTL_ADD)
    {
        if (found)
            rc = -err_exist;
        else if (ep->item_cnt_ >= EPOLL_MAX_ITEMS)
            rc = -err_nospc;
        else
        {
            struct epoll_item *ni = (struct epoll_item *)malloc_kern(sizeof(struct epoll_item));
            if (!ni)
                rc = -err_nomem;
            else
            {
                memset(ni, 0, sizeof(*ni));
                ni->fd_ = kargs.fd_;
                ni->node_ = t_node;
                ni->events_ = kargs.events_;
                ni->data_ = kargs.data_;
                ni->next_ = ep->items_;
                ep->items_ = ni;
                ep->item_cnt_++;
            }
        }
    }
    else if (kargs.op_ == EPOLL_CTL_MOD)
    {
        if (!found)
            rc = -err_noent;
        else
        {
            found->events_ = kargs.events_;
            found->data_ = kargs.data_;
            found->last_ready_ = 0;
            found->is_disabled_ = false;
        }
    }
    else if (kargs.op_ == EPOLL_CTL_DEL)
    {
        if (!found)
            rc = -err_noent;
        else
        {
            *pp = found->next_;
            ep->item_cnt_--;
            mfree_kern(found);
        }
    }
    else
    {
        rc = -err_inval;
    }
    spin_unlock_irqrestore(&epoll_lock__, flags);
    vfs__rel_node(t_node);
    vfs__rel_node(ep_node);
    return (u64)rc;
}
u64 sys_epoll_wait_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_epoll_wait_args kargs;
    if (!arg1 || uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (kargs.maxevents_ <= 0 || kargs.maxevents_ > EPOLL_MAX_ITEMS || !kargs.events_)
        return (u64)-err_inval;
    struct vfs_node *ep_node = vfs__get_fd(kargs.epfd_);
    if (!ep_node)
        return (u64)-err_badf;
    if (!is_epoll_node(ep_node))
    {
        vfs__rel_node(ep_node);
        return (u64)-err_inval;
    }
    struct epoll_obj *ep = (struct epoll_obj *)ep_node->ptr_;
    struct kepoll_event kout[EPOLL_MAX_ITEMS];
    int n = epoll__collect_events(ep, kout, kargs.maxevents_, true);
    if (n > 0 || kargs.timeout_ms_ == 0)
    {
        vfs__rel_node(ep_node);
        if (n > 0 && uaccess__to_user(kargs.events_, kout, (u64)n * sizeof(struct kepoll_event)) != 0)
            return (u64)-err_fault;
        return (u64)n;
    }
    u64 start_tick = timer_ticks__;
    u64 wait_ticks = (kargs.timeout_ms_ > 0) ? (((u64)(u32)kargs.timeout_ms_ + 3ULL) / 4ULL) : 0ULL;
    while (kargs.timeout_ms_ < 0 || (timer_ticks__ - start_tick) < wait_ticks)
    {
        if (cur_task && task__pending_unblocked(cur_task))
        {
            vfs__rel_node(ep_node);
            return (u64)-err_intr;
        }
        task__yield();
        n = epoll__collect_events(ep, kout, kargs.maxevents_, true);
        if (n > 0)
        {
            vfs__rel_node(ep_node);
            if (uaccess__to_user(kargs.events_, kout, (u64)n * sizeof(struct kepoll_event)) != 0)
                return (u64)-err_fault;
            return (u64)n;
        }
    }
    vfs__rel_node(ep_node);
    return 0;
}

// end