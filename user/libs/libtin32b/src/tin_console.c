// tin_console.c
// last updated: 20/11/2026
#include <triesta/console.h>
#include <triesta/raw.h>
tin_status tin_con_get_mode(tin_handle h, tin_con_mode *out_mode)
{
    if (!out_mode)
        return -err_fault;
    out_mode->size_ = sizeof(*out_mode);
    return (tin_status)tin_raw_call2(SYS_TIN_CON_GET_MODE, (i64)h, (i64)out_mode);
}
tin_status tin_con_set_mode(tin_handle h, const tin_con_mode *mode)
{
    if (!mode)
        return -err_fault;
    return (tin_status)tin_raw_call2(SYS_TIN_CON_SET_MODE, (i64)h, (i64)mode);
}
tin_status tin_con_get_size(tin_handle h, tin_con_size *out_size)
{
    if (!out_size)
        return -err_fault;
    out_size->size_ = sizeof(*out_size);
    return (tin_status)tin_raw_call2(SYS_TIN_CON_GET_SIZE, (i64)h, (i64)out_size);
}

// end