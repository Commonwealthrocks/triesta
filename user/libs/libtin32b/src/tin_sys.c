// tin_sys.c
// last updated: 20/11/2026
#include <triesta/sys.h>
#include <triesta/raw.h>
static volatile usize sysinfo_va__ = 0;
static inline u64 user_rdtsc(void)
{
    u32 lo = 0;
    u32 hi = 0;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}
const tin_sysinfo *tin_sys_info(void)
{
    usize va = __atomic_load_n(&sysinfo_va__, __ATOMIC_ACQUIRE);
    if (va)
        return (const tin_sysinfo *)va;
    void *mapped = (void *)0;
    if (tin_raw_call1(SYS_TIN_SYS_INFO, (i64)&mapped) != 0 || !mapped)
        return (const tin_sysinfo *)0;
    usize expected = 0;
    if (!__atomic_compare_exchange_n(&sysinfo_va__, &expected, (usize)mapped, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return (const tin_sysinfo *)expected;
    return (const tin_sysinfo *)mapped;
}
u64 tin_sys_mono_ns(void)
{
    const tin_sysinfo *info = tin_sys_info();
    if (!info || info->tsc_khz_ == 0)
        return 0;
    u64 now = user_rdtsc();
    u64 cycles = (now >= info->boot_tsc_) ? (now - info->boot_tsc_) : 0;
    u64 ms = cycles / info->tsc_khz_;
    u64 rem = cycles % info->tsc_khz_;
    return info->boot_mono_ns_ + (ms * 1000000ULL) + ((rem * 1000000ULL) / info->tsc_khz_);
}
i64 tin_sys_realtime_ns(void)
{
    const tin_sysinfo *info = tin_sys_info();
    if (!info)
        return 0;
    return info->realtime_epoch_ns_ + (i64)tin_sys_mono_ns();
}

// end
