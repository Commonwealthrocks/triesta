// chan.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
    tin_status tin_chan_create(u32 flags, tin_handle *out_a, tin_handle *out_b);
    tin_status tin_chan_send(tin_handle h, const void *msg, usize msg_len, const tin_handle *hs, usize nh, u32 flags);
    tin_status tin_chan_recv(tin_handle h, void *buf, usize buf_cap, usize *out_msg_len, tin_handle *out_hs, usize hs_cap, usize *out_nh, u32 flags);
#ifdef __cplusplus
}
#endif

// end