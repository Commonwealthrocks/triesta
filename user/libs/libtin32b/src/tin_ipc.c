// tin_ipc.c
// last updated: 20/11/2026
#include <triesta/chan.h>
#include <triesta/raw.h>
#include <triesta/wait.h>
#include "tin_abi_req.h"
tin_status tin_wait(const tin_handle *hs, usize count, u64 timeout_ns, usize *out_idx)
{
    if ((count > 0 && !hs) || !out_idx)
        return -err_fault;
    struct tin_wait_req req;
    req.size_ = sizeof(req);
    req.hs_ = hs;
    req.count_ = count;
    req.timeout_ns_ = timeout_ns;
    req.out_idx_ = out_idx;
    return (tin_status)tin_raw_call1(SYS_TIN_WAIT, (i64)&req);
}
tin_status tin_event_reset(tin_handle h)
{
    return (tin_status)tin_raw_call1(SYS_TIN_EVENT_RESET, (i64)h);
}
tin_status tin_timer_create(u32 flags, tin_handle *out_h)
{
    if (!out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    return (tin_status)tin_raw_call2(SYS_TIN_TIMER_CREATE, (i64)flags, (i64)out_h);
}
tin_status tin_timer_set(tin_handle h, u64 delay_ns, bool is_periodic)
{
    struct tin_timer_set_req req;
    req.size_ = sizeof(req);
    req.h_ = h;
    req.delay_ns_ = delay_ns;
    req.is_periodic_ = is_periodic ? 1U : 0U;
    return (tin_status)tin_raw_call1(SYS_TIN_TIMER_SET, (i64)&req);
}
tin_status tin_chan_create(u32 flags, tin_handle *out_a, tin_handle *out_b)
{
    if (!out_a || !out_b)
        return -err_fault;
    *out_a = TIN_HANDLE_INVALID;
    *out_b = TIN_HANDLE_INVALID;
    return (tin_status)tin_raw_call3(SYS_TIN_CHAN_CREATE, (i64)flags, (i64)out_a, (i64)out_b);
}
tin_status tin_chan_send(tin_handle h, const void *msg, usize msg_len, const tin_handle *hs, usize nh, u32 flags)
{
    if ((msg_len > 0 && !msg) || (nh > 0 && !hs))
        return -err_fault;
    struct tin_chan_msg_req req;
    req.size_ = sizeof(req);
    req.h_ = h;
    req.msg_ = (void *)msg;
    req.msg_cap_ = msg_len;
    req.out_msg_len_ = (usize *)0;
    req.hs_ = (tin_handle *)hs;
    req.nh_cap_ = nh;
    req.out_nh_ = (usize *)0;
    req.flags_ = flags;
    return (tin_status)tin_raw_call1(SYS_TIN_CHAN_SEND, (i64)&req);
}
tin_status tin_chan_recv(tin_handle h, void *buf, usize buf_cap, usize *out_msg_len, tin_handle *out_hs, usize hs_cap, usize *out_nh, u32 flags)
{
    if ((buf_cap > 0 && !buf) || (hs_cap > 0 && !out_hs))
        return -err_fault;
    struct tin_chan_msg_req req;
    req.size_ = sizeof(req);
    req.h_ = h;
    req.msg_ = buf;
    req.msg_cap_ = buf_cap;
    req.out_msg_len_ = out_msg_len;
    req.hs_ = out_hs;
    req.nh_cap_ = hs_cap;
    req.out_nh_ = out_nh;
    req.flags_ = flags;
    return (tin_status)tin_raw_call1(SYS_TIN_CHAN_RECV, (i64)&req);
}

// end