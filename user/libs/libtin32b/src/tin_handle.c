// tin_handle.c
// last updated: 20/11/2026
#include <triesta/handle.h>
#include <triesta/raw.h>
#include <triesta/wait.h>
tin_status tin_handle_close(tin_handle h)
{
    return (tin_status)tin_raw_call1(SYS_TIN_HANDLE_CLOSE, (i64)h);
}
tin_status tin_handle_dup(tin_handle h, tin_rights rights, tin_handle *out_h)
{
    if (!out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    return (tin_status)tin_raw_call3(SYS_TIN_HANDLE_DUP, (i64)h, (i64)rights, (i64)out_h);
}
tin_status tin_handle_info(tin_handle h, tin_handle_desc *out_info)
{
    if (!out_info)
        return -err_fault;
    out_info->size_ = sizeof(*out_info);
    return (tin_status)tin_raw_call2(SYS_TIN_HANDLE_INFO, (i64)h, (i64)out_info);
}
tin_status tin_event_create(u32 flags, tin_handle *out_h)
{
    if (!out_h)
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    return (tin_status)tin_raw_call2(SYS_TIN_EVENT_CREATE, (i64)flags, (i64)out_h);
}
tin_status tin_event_signal(tin_handle h)
{
    return (tin_status)tin_raw_call1(SYS_TIN_EVENT_SIGNAL, (i64)h);
}

// end