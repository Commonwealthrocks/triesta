// wait.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
    tin_status tin_event_create(u32 flags, tin_handle *out_h);
    tin_status tin_event_signal(tin_handle h);
#ifdef __cplusplus
}
#endif

// end