// console.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_CON_CANON (1U << 0)
#define TIN_CON_ECHO (1U << 1)
#define TIN_CON_SIG (1U << 2)
#define TIN_CON_OPOST (1U << 3)
    typedef struct tin_con_mode
    {
        usize size_;
        u32 flags_;
    } tin_con_mode;
    typedef struct tin_con_size
    {
        usize size_;
        u16 rows_;
        u16 cols_;
    } tin_con_size;
    tin_status tin_con_get_mode(tin_handle h, tin_con_mode *out_mode);
    tin_status tin_con_set_mode(tin_handle h, const tin_con_mode *mode);
    tin_status tin_con_get_size(tin_handle h, tin_con_size *out_size);
#ifdef __cplusplus
}
#endif

// end