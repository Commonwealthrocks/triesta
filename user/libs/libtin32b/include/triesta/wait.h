// wait.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_EVENT_AUTO (1U << 0)
    tin_status tin_wait(const tin_handle *hs, usize count, u64 timeout_ns, usize *out_idx);
    tin_status tin_event_create(u32 flags, tin_handle *out_h);
    tin_status tin_event_signal(tin_handle h);
    tin_status tin_event_reset(tin_handle h);
    tin_status tin_timer_create(u32 flags, tin_handle *out_h);
    tin_status tin_timer_set(tin_handle h, u64 delay_ns, bool is_periodic);
#ifdef __cplusplus
}
#endif

// end
