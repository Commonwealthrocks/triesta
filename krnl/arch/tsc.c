// tsc.c
// last updated: 17/11/2026
#include "arch/tsc.h"
#include "drivers/pit.h"
#include "core/serial.h"
#include "core/io.h"
static u64 boot_tsc__ = 0;
static u64 tsc_khz__ = 2500000;
void tsc__init(void)
{
    boot_tsc__ = fetch_rdtsc();
    u64 t0 = fetch_rdtsc();
    u64 waited_us = pit__calib_wait_ms(10);
    u64 t1 = fetch_rdtsc();
    if (waited_us > 0 && t1 > t0)
    {
        u64 delta = t1 - t0;
        u64 khz = (delta * 1000ULL) / waited_us;
        if (khz >= 100000 && khz <= 10000000)
            tsc_khz__ = khz;
    }
    else
    {
        u32 max_leaf = 0, ebx = 0, ecx = 0, edx = 0;
        __asm__ __volatile__("cpuid" : "=a"(max_leaf), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0));
        if (max_leaf >= 0x16)
        {
            u32 eax16 = 0;
            __asm__ __volatile__("cpuid" : "=a"(eax16), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0x16));
            u64 base_khz = (u64)(eax16 & 0xFFFFU) * 1000ULL;
            if (base_khz >= 100000 && base_khz <= 10000000)
                tsc_khz__ = base_khz;
        }
    }
    serial__puts("kernel: calibrated CPU TSC: ");
    serial__put_dec(tsc_khz__ / 1000);
    serial__puts("MHz (");
    serial__put_dec(tsc_khz__);
    serial__puts("KHz).\n");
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
    u64 target = fetch_rdtsc() + ((ns * tsc_khz__) / 1000000ULL);
    while (fetch_rdtsc() < target)
        __asm__ __volatile__("pause");
}

// end