// sys.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
    tin_status tin_sys_mount(const char *dev, usize dev_len, const char *target, usize target_len, const char *fstype, usize fstype_len);
    tin_status tin_sys_umount(const char *target, usize target_len);
#ifdef __cplusplus
}
#endif

// end