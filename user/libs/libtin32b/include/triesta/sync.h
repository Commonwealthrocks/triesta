// sync.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
    tin_status tin_futex_wait(volatile i32 *uaddr, i32 expected, u64 timeout_ns);
    tin_status tin_futex_wake(volatile i32 *uaddr, i32 max_wake, i32 *out_woken);
#ifdef __cplusplus
}
#endif

// end
