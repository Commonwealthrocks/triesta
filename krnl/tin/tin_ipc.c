// tin_ipc.c
// last updated: 26/12/2026
#include "tin/tin_obj.h"
#include "core/task.h"
#include "core/wait.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "posix/errno.h"
#include "syscalls/uaccess.h"
extern volatile u64 timer_ticks__;
struct wait_queue tin_wait_wq__ = {SMP_SPINLOCK_INIT, 0};
void tin_wait__pulse(struct wait_queue *obj_wq)
{
    if (obj_wq)
        wq__wake_all(obj_wq);
    wq__wake_all(&tin_wait_wq__);
}
struct tin_event_obj
{
    struct tin_kobj base_;
    smp_spinlock_t lock__;
    u32 flags_;
    u32 signaled_;
    struct wait_queue wq_;
};
static void tin_event__destroy(struct tin_kobj *obj)
{
    if (obj)
        mfree_kern(obj);
}
static bool tin_event__is_ready(struct tin_kobj *obj, u64 *out_next_tick)
{
    (void)out_next_tick;
    struct tin_event_obj *ev = (struct tin_event_obj *)obj;
    return __atomic_load_n(&ev->signaled_, __ATOMIC_ACQUIRE) != 0;
}
static const struct tin_kobj_ops tin_event_ops__ = {
    .destroy_ = tin_event__destroy,
    .is_ready_ = tin_event__is_ready};
u64 sys_tin__event_create(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u32 flags = (u32)arg1;
    tin_handle *user_out = (tin_handle *)arg2;
    if ((flags & ~TIN_ABI_EVENT_AUTO) != 0)
        return (u64)-err_inval;
    if (!user_out)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    struct tin_event_obj *ev = (struct tin_event_obj *)malloc_kern(sizeof(*ev));
    if (!ev)
        return (u64)-err_nomem;
    memset(ev, 0, sizeof(*ev));
    ev->base_.kind_ = _tin_kind_event;
    ev->base_.refcount_ = 1;
    ev->base_.ops_ = &tin_event_ops__;
    ev->lock__ = SMP_SPINLOCK_INIT;
    ev->flags_ = flags;
    wq__init(&ev->wq_);
    tin_handle h = TIN_HANDLE_INVALID;
    tin_rights rights = TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT | TIN_RIGHT_SIGNAL;
    int rc = hnd__alloc(tbl, &ev->base_, rights, flags, &h);
    tin_kobj__unref(&ev->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(user_out, &h, sizeof(h)) != 0)
    {
        hnd__close(tbl, h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__event_signal(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_event, TIN_RIGHT_SIGNAL, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_event_obj *ev = (struct tin_event_obj *)obj;
    irq_flags_t f;
    spin_lock_irqsave(&ev->lock__, &f);
    __atomic_store_n(&ev->signaled_, 1U, __ATOMIC_RELEASE);
    spin_unlock_irqrestore(&ev->lock__, f);
    tin_wait__pulse(&ev->wq_);
    tin_kobj__unref(obj);
    return 0;
}
u64 sys_tin__event_reset(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_event, TIN_RIGHT_SIGNAL, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_event_obj *ev = (struct tin_event_obj *)obj;
    __atomic_store_n(&ev->signaled_, 0U, __ATOMIC_RELEASE);
    tin_kobj__unref(obj);
    return 0;
}
struct tin_timer_obj
{
    struct tin_kobj base_;
    smp_spinlock_t lock__;
    bool armed_;
    bool is_periodic_;
    u64 deadline_tick_;
    u64 period_ticks_;
};
static void tin_timer__destroy(struct tin_kobj *obj)
{
    if (obj)
        mfree_kern(obj);
}
static bool tin_timer__is_ready(struct tin_kobj *obj, u64 *out_next_tick)
{
    struct tin_timer_obj *tm = (struct tin_timer_obj *)obj;
    irq_flags_t f;
    spin_lock_irqsave(&tm->lock__, &f);
    if (!tm->armed_)
    {
        spin_unlock_irqrestore(&tm->lock__, f);
        return false;
    }
    u64 now = timer_ticks__;
    if (now >= tm->deadline_tick_)
    {
        spin_unlock_irqrestore(&tm->lock__, f);
        return true;
    }
    if (out_next_tick && (*out_next_tick == 0 || tm->deadline_tick_ < *out_next_tick))
        *out_next_tick = tm->deadline_tick_;
    spin_unlock_irqrestore(&tm->lock__, f);
    return false;
}
static const struct tin_kobj_ops tin_timer_ops__ = {
    .destroy_ = tin_timer__destroy,
    .is_ready_ = tin_timer__is_ready};
u64 sys_tin__timer_create(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if ((u32)arg1 != 0)
        return (u64)-err_inval;
    tin_handle *user_out = (tin_handle *)arg2;
    if (!user_out)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    struct tin_timer_obj *tm = (struct tin_timer_obj *)malloc_kern(sizeof(*tm));
    if (!tm)
        return (u64)-err_nomem;
    memset(tm, 0, sizeof(*tm));
    tm->base_.kind_ = _tin_kind_timer;
    tm->base_.refcount_ = 1;
    tm->base_.ops_ = &tin_timer_ops__;
    tm->lock__ = SMP_SPINLOCK_INIT;
    tin_handle h = TIN_HANDLE_INVALID;
    tin_rights rights = TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT | TIN_RIGHT_SIGNAL;
    int rc = hnd__alloc(tbl, &tm->base_, rights, 0, &h);
    tin_kobj__unref(&tm->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(user_out, &h, sizeof(h)) != 0)
    {
        hnd__close(tbl, h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__timer_set(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_timer_set_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.is_periodic_ > 1U)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    rc = hnd__get(tbl, req.h_, _tin_kind_timer, TIN_RIGHT_SIGNAL, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_timer_obj *tm = (struct tin_timer_obj *)obj;
    irq_flags_t f;
    spin_lock_irqsave(&tm->lock__, &f);
    if (req.delay_ns_ == 0 && !req.is_periodic_)
    {
        tm->armed_ = false;
        tm->is_periodic_ = false;
        tm->period_ticks_ = 0;
    }
    else
    {
        u64 ticks = (req.delay_ns_ / 4000000ULL) + ((req.delay_ns_ % 4000000ULL) ? 1ULL : 0ULL);
        if (ticks == 0)
            ticks = 1;
        tm->armed_ = true;
        tm->is_periodic_ = (req.is_periodic_ != 0);
        tm->period_ticks_ = ticks;
        tm->deadline_tick_ = timer_ticks__ + ticks;
    }
    spin_unlock_irqrestore(&tm->lock__, f);
    tin_wait__pulse(0);
    tin_kobj__unref(obj);
    return 0;
}
struct tin_chan_cap
{
    struct tin_kobj *obj_;
    tin_rights rights_;
    u32 flags_;
};
struct tin_chan_msg
{
    u8 *data_;
    u32 len_;
    u32 nh_;
    struct tin_chan_cap caps_[TIN_ABI_MAX_MSG_HND];
};
struct tin_chan_ep;
struct tin_chan_core
{
    smp_spinlock_t lock__;
    i32 refcnt_;
    bool closed_[2];
    struct wait_queue rx_wq_[2];
    struct wait_queue tx_wq_[2];
    struct tin_chan_msg q_[2][TIN_ABI_MAX_QUEUE];
    u32 head_[2];
    u32 tail_[2];
    u32 count_[2];
};
struct tin_chan_ep
{
    struct tin_kobj base_;
    struct tin_chan_core *core_;
    int side_;
};
#define TIN_MAX_ACTIVE_CHANS 256
static volatile i32 tin_chan_active__ = 0;
static void free_chan_msg_contents(struct tin_chan_msg *m)
{
    if (m->data_)
    {
        mfree_kern(m->data_);
        m->data_ = 0;
    }
    for (u32 i = 0; i < m->nh_; i++)
    {
        if (m->caps_[i].obj_)
        {
            tin_kobj__unref(m->caps_[i].obj_);
            m->caps_[i].obj_ = 0;
        }
    }
    m->len_ = 0;
    m->nh_ = 0;
}
static void tin_chan__destroy(struct tin_kobj *obj)
{
    struct tin_chan_ep *ep = (struct tin_chan_ep *)obj;
    if (!ep)
        return;
    struct tin_chan_core *c = ep->core_;
    if (c)
    {
        int s = ep->side_ & 1;
        int peer = s ^ 1;
        irq_flags_t f;
        spin_lock_irqsave(&c->lock__, &f);
        c->closed_[s] = true;
        while (c->count_[s] > 0)
        {
            struct tin_chan_msg *m = &c->q_[s][c->head_[s]];
            struct tin_chan_msg copy = *m;
            memset(m, 0, sizeof(*m));
            c->head_[s] = (c->head_[s] + 1U) % TIN_ABI_MAX_QUEUE;
            c->count_[s]--;
            spin_unlock_irqrestore(&c->lock__, f);
            free_chan_msg_contents(&copy);
            spin_lock_irqsave(&c->lock__, &f);
        }
        bool free_core = (__atomic_sub_fetch(&c->refcnt_, 1, __ATOMIC_ACQ_REL) <= 0);
        spin_unlock_irqrestore(&c->lock__, f);
        if (!free_core)
        {
            tin_wait__pulse(&c->rx_wq_[peer]);
            tin_wait__pulse(&c->tx_wq_[peer]);
        }
        else
        {
            while (c->count_[peer] > 0)
            {
                struct tin_chan_msg *m = &c->q_[peer][c->head_[peer]];
                c->head_[peer] = (c->head_[peer] + 1U) % TIN_ABI_MAX_QUEUE;
                c->count_[peer]--;
                free_chan_msg_contents(m);
            }
            mfree_kern(c);
            __atomic_sub_fetch(&tin_chan_active__, 1, __ATOMIC_RELEASE);
        }
    }
    mfree_kern(ep);
}
static bool tin_chan__is_ready(struct tin_kobj *obj, u64 *out_next_tick)
{
    (void)out_next_tick;
    struct tin_chan_ep *ep = (struct tin_chan_ep *)obj;
    struct tin_chan_core *c = ep->core_;
    int s = ep->side_ & 1;
    int peer = s ^ 1;
    irq_flags_t f;
    spin_lock_irqsave(&c->lock__, &f);
    bool rdy = (c->count_[s] > 0 || c->closed_[peer]);
    spin_unlock_irqrestore(&c->lock__, f);
    return rdy;
}
static const struct tin_kobj_ops tin_chan_ops__ = {
    .destroy_ = tin_chan__destroy,
    .is_ready_ = tin_chan__is_ready};
u64 sys_tin__chan_create(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u32 flags = (u32)arg1;
    tin_handle *user_pair = (tin_handle *)arg2;
    if ((flags & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (!user_pair)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    if (__atomic_add_fetch(&tin_chan_active__, 1, __ATOMIC_ACQ_REL) > TIN_MAX_ACTIVE_CHANS)
    {
        __atomic_sub_fetch(&tin_chan_active__, 1, __ATOMIC_RELEASE);
        return (u64)-err_mfile;
    }
    struct tin_chan_core *core = (struct tin_chan_core *)malloc_kern(sizeof(*core));
    struct tin_chan_ep *ep0 = (struct tin_chan_ep *)malloc_kern(sizeof(*ep0));
    struct tin_chan_ep *ep1 = (struct tin_chan_ep *)malloc_kern(sizeof(*ep1));
    if (!core || !ep0 || !ep1)
    {
        if (ep1)
            mfree_kern(ep1);
        if (ep0)
            mfree_kern(ep0);
        if (core)
            mfree_kern(core);
        __atomic_sub_fetch(&tin_chan_active__, 1, __ATOMIC_RELEASE);
        return (u64)-err_nomem;
    }
    memset(core, 0, sizeof(*core));
    core->lock__ = SMP_SPINLOCK_INIT;
    core->refcnt_ = 2;
    wq__init(&core->rx_wq_[0]);
    wq__init(&core->rx_wq_[1]);
    wq__init(&core->tx_wq_[0]);
    wq__init(&core->tx_wq_[1]);
    memset(ep0, 0, sizeof(*ep0));
    ep0->base_.kind_ = _tin_kind_chan;
    ep0->base_.refcount_ = 1;
    ep0->base_.ops_ = &tin_chan_ops__;
    ep0->core_ = core;
    ep0->side_ = 0;
    memset(ep1, 0, sizeof(*ep1));
    ep1->base_.kind_ = _tin_kind_chan;
    ep1->base_.refcount_ = 1;
    ep1->base_.ops_ = &tin_chan_ops__;
    ep1->core_ = core;
    ep1->side_ = 1;
    tin_rights rights = TIN_RIGHT_READ | TIN_RIGHT_WRITE | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_WAIT;
    tin_handle hs[2] = {TIN_HANDLE_INVALID, TIN_HANDLE_INVALID};
    int rc0 = hnd__alloc(tbl, &ep0->base_, rights, flags, &hs[0]);
    tin_kobj__unref(&ep0->base_);
    if (rc0 != 0)
    {
        tin_kobj__unref(&ep1->base_);
        return (u64)rc0;
    }
    int rc1 = hnd__alloc(tbl, &ep1->base_, rights, flags, &hs[1]);
    tin_kobj__unref(&ep1->base_);
    if (rc1 != 0)
    {
        hnd__close(tbl, hs[0]);
        return (u64)rc1;
    }
    if (uaccess__to_user(user_pair, hs, sizeof(hs)) != 0)
    {
        hnd__close(tbl, hs[0]);
        hnd__close(tbl, hs[1]);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__chan_send(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_chan_msg_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (req.msg_cap_ > TIN_ABI_MAX_MSG || req.nh_cap_ > TIN_ABI_MAX_MSG_HND)
        return (u64)-err_msgsize;
    if (req.msg_cap_ > 0 && !req.msg_)
        return (u64)-err_fault;
    if (req.nh_cap_ > 0 && !req.hs_)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    u32 hflags = 0;
    rc = hnd__get(tbl, req.h_, _tin_kind_chan, TIN_RIGHT_WRITE, &obj, 0, &hflags);
    if (rc != 0)
        return (u64)rc;
    struct tin_chan_ep *ep = (struct tin_chan_ep *)obj;
    struct tin_chan_core *c = ep->core_;
    int peer = (ep->side_ & 1) ^ 1;
    struct tin_chan_msg msg;
    memset(&msg, 0, sizeof(msg));
    if (req.msg_cap_ > 0)
    {
        msg.data_ = (u8 *)malloc_kern(req.msg_cap_);
        if (!msg.data_)
        {
            tin_kobj__unref(obj);
            return (u64)-err_nomem;
        }
        if (uaccess__from_user(msg.data_, req.msg_, req.msg_cap_) != 0)
        {
            free_chan_msg_contents(&msg);
            tin_kobj__unref(obj);
            return (u64)-err_fault;
        }
        msg.len_ = (u32)req.msg_cap_;
    }
    if (req.nh_cap_ > 0)
    {
        tin_handle in_hs[TIN_ABI_MAX_MSG_HND];
        if (uaccess__from_user(in_hs, req.hs_, req.nh_cap_ * sizeof(tin_handle)) != 0)
        {
            free_chan_msg_contents(&msg);
            tin_kobj__unref(obj);
            return (u64)-err_fault;
        }
        for (usize i = 0; i < req.nh_cap_; i++)
        {
            struct tin_kobj *to_send = 0;
            tin_rights sr = 0;
            u32 sf = 0;
            rc = hnd__get(tbl, in_hs[i], _tin_kind_none, TIN_RIGHT_TRANSFER, &to_send, &sr, &sf);
            if (rc != 0)
            {
                free_chan_msg_contents(&msg);
                tin_kobj__unref(obj);
                return (u64)rc;
            }
            if (to_send->kind_ == _tin_kind_chan)
            {
                tin_kobj__unref(to_send);
                free_chan_msg_contents(&msg);
                tin_kobj__unref(obj);
                return (u64)-err_inval;
            }
            msg.caps_[msg.nh_].obj_ = to_send;
            msg.caps_[msg.nh_].rights_ = sr;
            msg.caps_[msg.nh_].flags_ = sf;
            msg.nh_++;
        }
    }
    bool nonblock = ((req.flags_ | hflags) & TIN_ABI_FLAG_NONBLOCK) != 0;
    irq_flags_t f;
    spin_lock_irqsave(&c->lock__, &f);
    while (c->count_[peer] >= TIN_ABI_MAX_QUEUE)
    {
        if (c->closed_[peer])
        {
            spin_unlock_irqrestore(&c->lock__, f);
            free_chan_msg_contents(&msg);
            tin_kobj__unref(obj);
            return (u64)-err_pipe;
        }
        if (nonblock)
        {
            spin_unlock_irqrestore(&c->lock__, f);
            free_chan_msg_contents(&msg);
            tin_kobj__unref(obj);
            return (u64)-err_again;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&c->lock__, f);
            free_chan_msg_contents(&msg);
            tin_kobj__unref(obj);
            return (u64)-err_intr;
        }
        wq__sleep_unlock(&c->tx_wq_[ep->side_ & 1], &c->lock__, &f);
    }
    if (c->closed_[peer])
    {
        spin_unlock_irqrestore(&c->lock__, f);
        free_chan_msg_contents(&msg);
        tin_kobj__unref(obj);
        return (u64)-err_pipe;
    }
    c->q_[peer][c->tail_[peer]] = msg;
    c->tail_[peer] = (c->tail_[peer] + 1U) % TIN_ABI_MAX_QUEUE;
    c->count_[peer]++;
    spin_unlock_irqrestore(&c->lock__, f);
    tin_wait__pulse(&c->rx_wq_[peer]);
    tin_kobj__unref(obj);
    return 0;
}
u64 sys_tin__chan_recv(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_chan_msg_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (req.msg_cap_ > TIN_ABI_MAX_MSG || req.nh_cap_ > TIN_ABI_MAX_MSG_HND)
        return (u64)-err_inval;
    if ((req.msg_cap_ > 0 && !is_user_ptr_valid(req.msg_, req.msg_cap_)) ||
        (req.nh_cap_ > 0 && !is_user_ptr_valid(req.hs_, req.nh_cap_ * sizeof(tin_handle))) ||
        (req.out_msg_len_ && !is_user_ptr_valid(req.out_msg_len_, sizeof(usize))) ||
        (req.out_nh_ && !is_user_ptr_valid(req.out_nh_, sizeof(usize))))
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    u32 hflags = 0;
    rc = hnd__get(tbl, req.h_, _tin_kind_chan, TIN_RIGHT_READ, &obj, 0, &hflags);
    if (rc != 0)
        return (u64)rc;
    struct tin_chan_ep *ep = (struct tin_chan_ep *)obj;
    struct tin_chan_core *c = ep->core_;
    int me = ep->side_ & 1;
    int peer = me ^ 1;
    bool nonblock = ((req.flags_ | hflags) & TIN_ABI_FLAG_NONBLOCK) != 0;
    irq_flags_t f;
    spin_lock_irqsave(&c->lock__, &f);
    while (c->count_[me] == 0)
    {
        if (c->closed_[peer])
        {
            spin_unlock_irqrestore(&c->lock__, f);
            tin_kobj__unref(obj);
            return (u64)-err_pipe;
        }
        if (nonblock)
        {
            spin_unlock_irqrestore(&c->lock__, f);
            tin_kobj__unref(obj);
            return (u64)-err_again;
        }
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&c->lock__, f);
            tin_kobj__unref(obj);
            return (u64)-err_intr;
        }
        wq__sleep_unlock(&c->rx_wq_[me], &c->lock__, &f);
    }
    struct tin_chan_msg *head_msg = &c->q_[me][c->head_[me]];
    if ((u64)head_msg->len_ > req.msg_cap_ || (u64)head_msg->nh_ > req.nh_cap_)
    {
        usize need_len = head_msg->len_;
        usize need_nh = head_msg->nh_;
        spin_unlock_irqrestore(&c->lock__, f);
        if (req.out_msg_len_)
            uaccess__to_user(req.out_msg_len_, &need_len, sizeof(need_len));
        if (req.out_nh_)
            uaccess__to_user(req.out_nh_, &need_nh, sizeof(need_nh));
        tin_kobj__unref(obj);
        return (u64)-err_2big;
    }
    struct tin_chan_msg msg = *head_msg;
    memset(head_msg, 0, sizeof(*head_msg));
    c->head_[me] = (c->head_[me] + 1U) % TIN_ABI_MAX_QUEUE;
    c->count_[me]--;
    spin_unlock_irqrestore(&c->lock__, f);
    wq__wake_all(&c->tx_wq_[peer]);
    tin_wait__pulse(0);
    int out_err = 0;
    if (msg.len_ > 0 && uaccess__to_user(req.msg_, msg.data_, msg.len_) != 0)
        out_err = -err_fault;
    tin_handle recv_hs[TIN_ABI_MAX_MSG_HND];
    u32 installed = 0;
    for (u32 i = 0; i < msg.nh_ && out_err == 0; i++)
    {
        out_err = hnd__alloc(tbl, msg.caps_[i].obj_, msg.caps_[i].rights_, msg.caps_[i].flags_, &recv_hs[i]);
        if (out_err == 0)
            installed++;
    }
    if (out_err == 0 && msg.nh_ > 0 && uaccess__to_user(req.hs_, recv_hs, (u64)msg.nh_ * sizeof(tin_handle)) != 0)
        out_err = -err_fault;
    usize out_mlen = msg.len_;
    usize out_nh = msg.nh_;
    if (out_err == 0 && req.out_msg_len_ && uaccess__to_user(req.out_msg_len_, &out_mlen, sizeof(out_mlen)) != 0)
        out_err = -err_fault;
    if (out_err == 0 && req.out_nh_ && uaccess__to_user(req.out_nh_, &out_nh, sizeof(out_nh)) != 0)
        out_err = -err_fault;
    if (out_err != 0)
    {
        for (u32 i = 0; i < installed; i++)
            hnd__close(tbl, recv_hs[i]);
        free_chan_msg_contents(&msg);
        tin_kobj__unref(obj);
        return (u64)out_err;
    }
    free_chan_msg_contents(&msg);
    tin_kobj__unref(obj);
    return 0;
}
static int check_wait_ready(struct tin_kobj **objs, usize count, u64 *out_next_tick, usize *out_ready_idx, bool consume)
{
    for (usize i = 0; i < count; i++)
    {
        if (!objs[i] || !objs[i]->ops_ || !objs[i]->ops_->is_ready_)
            return -err_inval;
        if (objs[i]->ops_->is_ready_(objs[i], out_next_tick))
        {
            if (consume && objs[i]->kind_ == _tin_kind_event)
            {
                struct tin_event_obj *ev = (struct tin_event_obj *)objs[i];
                if (ev->flags_ & TIN_ABI_EVENT_AUTO)
                {
                    if (__atomic_exchange_n(&ev->signaled_, 0U, __ATOMIC_ACQ_REL) == 0)
                        continue;
                }
            }
            else if (objs[i]->kind_ == _tin_kind_timer)
            {
                struct tin_timer_obj *tm = (struct tin_timer_obj *)objs[i];
                irq_flags_t f;
                spin_lock_irqsave(&tm->lock__, &f);
                if (!tm->armed_ || timer_ticks__ < tm->deadline_tick_)
                {
                    spin_unlock_irqrestore(&tm->lock__, f);
                    continue;
                }
                if (consume)
                {
                    if (tm->is_periodic_)
                        tm->deadline_tick_ = timer_ticks__ + tm->period_ticks_;
                    else
                        tm->armed_ = false;
                }
                spin_unlock_irqrestore(&tm->lock__, f);
            }
            *out_ready_idx = i;
            return 1;
        }
    }
    return 0;
}
u64 sys_tin__wait(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_wait_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.count_ == 0 || req.count_ > TIN_ABI_MAX_WAIT)
        return (u64)-err_inval;
    if (!req.hs_ || !req.out_idx_)
        return (u64)-err_fault;
    tin_handle hs_stack[64];
    struct tin_kobj *objs_stack[64];
    tin_handle *hs = hs_stack;
    struct tin_kobj **objs = objs_stack;
    if (req.count_ > 64)
    {
        hs = (tin_handle *)malloc_kern(req.count_ * sizeof(tin_handle));
        objs = (struct tin_kobj **)malloc_kern(req.count_ * sizeof(struct tin_kobj *));
        if (!hs || !objs)
        {
            if (hs && hs != hs_stack)
                mfree_kern(hs);
            if (objs && objs != objs_stack)
                mfree_kern(objs);
            return (u64)-err_nomem;
        }
    }
    if (uaccess__from_user(hs, req.hs_, req.count_ * sizeof(tin_handle)) != 0)
    {
        if (hs != hs_stack)
            mfree_kern(hs);
        if (objs != objs_stack)
            mfree_kern(objs);
        return (u64)-err_fault;
    }
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
    {
        if (hs != hs_stack)
            mfree_kern(hs);
        if (objs != objs_stack)
            mfree_kern(objs);
        return (u64)-err_badf;
    }
    memset(objs, 0, req.count_ * sizeof(struct tin_kobj *));
    for (usize i = 0; i < req.count_; i++)
    {
        rc = hnd__get(tbl, hs[i], _tin_kind_none, TIN_RIGHT_WAIT, &objs[i], 0, 0);
        if (rc != 0)
        {
            for (usize j = 0; j < i; j++)
                tin_kobj__unref(objs[j]);
            if (hs != hs_stack)
                mfree_kern(hs);
            if (objs != objs_stack)
                mfree_kern(objs);
            return (u64)rc;
        }
        if (!objs[i]->ops_ || !objs[i]->ops_->is_ready_)
        {
            for (usize j = 0; j <= i; j++)
                tin_kobj__unref(objs[j]);
            if (hs != hs_stack)
                mfree_kern(hs);
            if (objs != objs_stack)
                mfree_kern(objs);
            return (u64)-err_inval;
        }
    }
    bool has_timeout = (req.timeout_ns_ != TIN_ABI_WAIT_FOREVER);
    u64 user_deadline = 0;
    if (has_timeout && req.timeout_ns_ > 0)
    {
        u64 ticks = (req.timeout_ns_ / 4000000ULL) + ((req.timeout_ns_ % 4000000ULL) ? 1ULL : 0ULL);
        if (ticks == 0)
            ticks = 1;
        user_deadline = timer_ticks__ + ticks;
    }
    int final_rc = 0;
    usize ready_idx = 0;
    u32 start_wake = cur_task ? __atomic_load_n(&cur_task->wake_seq_, __ATOMIC_ACQUIRE) : 0U;
    for (;;)
    {
        u64 next_tick = user_deadline;
        int chk = check_wait_ready(objs, req.count_, &next_tick, &ready_idx, true);
        if (chk < 0)
        {
            final_rc = chk;
            break;
        }
        if (chk > 0)
        {
            if (uaccess__to_user(req.out_idx_, &ready_idx, sizeof(ready_idx)) != 0)
                final_rc = -err_fault;
            break;
        }
        if (has_timeout && req.timeout_ns_ == 0)
        {
            final_rc = -err_timedout;
            break;
        }
        if (has_timeout && timer_ticks__ >= user_deadline)
        {
            final_rc = -err_timedout;
            break;
        }
        if (cur_task && (task__pending_unblocked(cur_task) || __atomic_load_n(&cur_task->wake_seq_, __ATOMIC_ACQUIRE) != start_wake))
        {
            final_rc = -err_intr;
            break;
        }
        bool use_timer = (next_tick > 0);
        if (use_timer)
        {
            u64 sleep_ticks = (next_tick > timer_ticks__) ? (next_tick - timer_ticks__) : 1ULL;
            if (sleep_ticks > 25ULL)
                sleep_ticks = 25ULL;
            cur_task->wake_tick_ = timer_ticks__ + sleep_ticks;
        }
        struct wait_queue_entry entry;
        entry.task_ = cur_task;
        entry.next_ = 0;
        irq_flags_t orig_if = irq_save();
        irq_flags_t wf;
        spin_lock_irqsave(&tin_wait_wq__.lock__, &wf);
        entry.next_ = tin_wait_wq__.head_;
        tin_wait_wq__.head_ = &entry;
        cur_task->state_ = use_timer ? _task_sleeping : _task_waiting;
        if (use_timer)
            sched__arm_sleep_tick(cur_task->wake_tick_);
        spin_unlock_irqrestore(&tin_wait_wq__.lock__, wf);
        if (check_wait_ready(objs, req.count_, 0, &ready_idx, false) > 0)
            cur_task->state_ = _task_running;
        while (cur_task->state_ == (use_timer ? _task_sleeping : _task_waiting) &&
               (!use_timer || timer_ticks__ < cur_task->wake_tick_))
        {
            if (task__pending_unblocked(cur_task) ||
                __atomic_load_n(&cur_task->wake_seq_, __ATOMIC_ACQUIRE) != start_wake)
            {
                cur_task->state_ = _task_running;
                break;
            }
            smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
            __asm__ __volatile__("sti\n\thlt\n\tcli");
        }
        if (cur_task->state_ != _task_dead)
            cur_task->state_ = _task_running;
        spin_lock_irqsave(&tin_wait_wq__.lock__, &wf);
        struct wait_queue_entry **pp = &tin_wait_wq__.head_;
        while (*pp)
        {
            if (*pp == &entry)
            {
                *pp = entry.next_;
                break;
            }
            pp = &(*pp)->next_;
        }
        spin_unlock_irqrestore(&tin_wait_wq__.lock__, wf);
        irq_restore(orig_if);
    }
    for (usize i = 0; i < req.count_; i++)
        tin_kobj__unref(objs[i]);
    if (hs != hs_stack)
        mfree_kern(hs);
    if (objs != objs_stack)
        mfree_kern(objs);
    return (u64)final_rc;
}

// end