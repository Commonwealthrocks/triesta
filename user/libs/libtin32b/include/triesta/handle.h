// handle.h
// last updated: 21/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct tin_handle_desc
    {
        usize size_;
        u32 kind_;
        tin_rights rights_;
        u32 flags_;
        u32 refs_;
        i32 obj_id_;
    } tin_handle_desc;
    tin_status tin_handle_close(tin_handle h);
    tin_status tin_handle_dup(tin_handle h, tin_rights rights, tin_handle *out_h);
    tin_status tin_handle_info(tin_handle h, tin_handle_desc *out_info);
#ifdef __cplusplus
}
#endif

// end