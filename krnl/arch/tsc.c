// tsc.c
// last updated: 21/12/2026
#include "arch/tsc.h"
#include "drivers/hpet.h"
#include "core/serial.h"
static u64 boot_tsc__ = 0;
static u64 tsc_khz__ = 2500000;
static bool is_invariant_tsc__ = false;
static bool has_arat__ = false;
static bool is_cpuid_tsc_khz(u64 *out_khz)
{
    u32 max_leaf = 0, ebx = 0, ecx = 0, edx = 0;
    __asm__ __volatile__("cpuid" : "=a"(max_leaf), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0U));
    if (max_leaf >= 0x15U)
    {
        u32 a = 0, b = 0, c = 0, d = 0;
        __asm__ __volatile__("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x15U));
        if (a != 0 && b != 0 && c != 0)
        {
            u64 hz = ((u64)c * (u64)b) / (u64)a;
            u64 khz = hz / 1000ULL;
            if (khz >= 100000ULL && khz <= 10000000ULL)
            {
                *out_khz = khz;
                return true;
            }
        }
    }
    return false;
}
static bool is_cpuid16_khz(u64 *out_khz)
{
    u32 max_leaf = 0, ebx = 0, ecx = 0, edx = 0;
    __asm__ __volatile__("cpuid" : "=a"(max_leaf), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0U));
    if (max_leaf >= 0x16U)
    {
        u32 eax16 = 0;
        __asm__ __volatile__("cpuid" : "=a"(eax16), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x16U));
        u64 base_khz = (u64)(eax16 & 0xFFFFU) * 1000ULL;
        if (base_khz >= 100000ULL && base_khz <= 10000000ULL)
        {
            *out_khz = base_khz;
            return true;
        }
    }
    return false;
}
void tsc__init(void)
{
    u32 max_basic = 0, max_ext = 0, eax = 0, ebx = 0, ecx = 0, edx = 0;
    __asm__ __volatile__("cpuid" : "=a"(max_basic), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0U));
    if (max_basic >= 0x06U)
    {
        __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x06U));
        has_arat__ = (eax & (1U << 2)) != 0;
    }
    __asm__ __volatile__("cpuid" : "=a"(max_ext), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000000U));
    if (max_ext >= 0x80000007U)
    {
        __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x80000007U));
        is_invariant_tsc__ = (edx & (1U << 8)) != 0;
    }
    boot_tsc__ = fetch_rdtsc();
    const char *cal_src = "default";
    u64 khz = 0;
    if (is_cpuid_tsc_khz(&khz))
    {
        tsc_khz__ = khz;
        cal_src = "CPUID 0x15";
    }
    else
    {
        bool is_cal_ok = false;
        const char *wait_src = 0;
        u64 t0 = fetch_rdtsc();
        u64 waited_us = hpet__calib_wait_us(10000ULL, &wait_src);
        u64 t1 = fetch_rdtsc();
        if (waited_us > 0 && t1 > t0)
        {
            u64 delta = t1 - t0;
            u64 meas = (delta * 1000ULL) / waited_us;
            if (meas >= 100000ULL && meas <= 10000000ULL)
            {
                tsc_khz__ = meas;
                cal_src = wait_src ? wait_src : "ref";
                is_cal_ok = true;
            }
        }
        if (!is_cal_ok && is_cpuid16_khz(&khz))
        {
            tsc_khz__ = khz;
            cal_src = "CPUID 0x16";
        }
    }
    serial__puts("kernel: calibrated CPU TSC: ");
    serial__put_dec(tsc_khz__ / 1000ULL);
    serial__puts("MHz (");
    serial__put_dec(tsc_khz__);
    serial__puts("KHz, src=");
    serial__puts(cal_src);
    serial__puts(", inv=");
    serial__puts(is_invariant_tsc__ ? "yes" : "no");
    serial__puts(", arat=");
    serial__puts(has_arat__ ? "yes" : "no");
    serial__puts(").\n");
}
bool is_tsc_invariant(void)
{
    return is_invariant_tsc__;
}
bool has_cpu_arat(void)
{
    return has_arat__;
}
u64 tsc__fetch_khz(void)
{
    return tsc_khz__;
}
u64 tsc__fetch_ns(void)
{
    u64 cycles = fetch_rdtsc() - boot_tsc__;
    u64 ms = cycles / tsc_khz__;
    u64 rem = cycles % tsc_khz__;
    return (ms * 1000000ULL) + ((rem * 1000000ULL) / tsc_khz__);
}
u64 tsc__fetch_us(void)
{
    u64 cycles = fetch_rdtsc() - boot_tsc__;
    u64 ms = cycles / tsc_khz__;
    u64 rem = cycles % tsc_khz__;
    return (ms * 1000ULL) + ((rem * 1000ULL) / tsc_khz__);
}
void tsc__delay_ns(u64 ns)
{
    u64 start = fetch_rdtsc();
    u64 ticks = ((ns / 1000000ULL) * tsc_khz__) + (((ns % 1000000ULL) * tsc_khz__) / 1000000ULL);
    while ((fetch_rdtsc() - start) < ticks)
        __asm__ __volatile__("pause");
}
void tsc__delay_us(u64 us)
{
    u64 start = fetch_rdtsc();
    u64 ticks = ((us / 1000ULL) * tsc_khz__) + (((us % 1000ULL) * tsc_khz__) / 1000ULL);
    while ((fetch_rdtsc() - start) < ticks)
        __asm__ __volatile__("pause");
}
void tsc__delay_ms(u64 ms)
{
    u64 start = fetch_rdtsc();
    u64 ticks = ms * tsc_khz__;
    while ((fetch_rdtsc() - start) < ticks)
        __asm__ __volatile__("pause");
}

// end