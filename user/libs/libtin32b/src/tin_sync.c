// tin_sync.c
// last updated: 20/11/2026
#include <triesta/sync.h>
#include <triesta/raw.h>
tin_status tin_futex_wait(volatile i32 *uaddr, i32 expected, u64 timeout_ns)
{
    if (!uaddr)
        return -err_fault;
    return (tin_status)tin_raw_call3(SYS_TIN_FUTEX_WAIT, (i64)uaddr, (i64)expected, (i64)timeout_ns);
}
tin_status tin_futex_wake(volatile i32 *uaddr, i32 max_wake, i32 *out_woken)
{
    if (!uaddr)
        return -err_fault;
    if (out_woken)
        *out_woken = 0;
    i64 rc = tin_raw_call2(SYS_TIN_FUTEX_WAKE, (i64)uaddr, (i64)max_wake);
    if (rc < 0)
        return (tin_status)rc;
    if (out_woken)
        *out_woken = (i32)rc;
    return 0;
}

// end
