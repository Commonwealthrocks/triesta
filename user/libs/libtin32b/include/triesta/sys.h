// sys.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_SYSINFO_MAGIC 0x54494E5F53595331ULL
    typedef struct tin_sysinfo
    {
        u64 magic_;
        u32 version_;
        u32 page_size_;
        u32 cpu_count_;
        u32 tick_hz_;
        u64 tsc_khz_;
        u64 boot_tsc_;
        u64 boot_mono_ns_;
        i64 realtime_epoch_ns_;
        u8 boot_id_[16];
    } tin_sysinfo;
    const tin_sysinfo *tin_sys_info(void);
    u64 tin_sys_mono_ns(void);
    i64 tin_sys_realtime_ns(void);
    tin_status tin_sys_mount(const char *dev, usize dev_len, const char *target, usize target_len, const char *fstype, usize fstype_len);
    tin_status tin_sys_umount(const char *target, usize target_len);
#ifdef __cplusplus
}
#endif

// end