// hpet.c
// last updated: 21/12/2026
#include "drivers/hpet.h"
#include "drivers/pit.h"
#include "arch/acpi.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "mm/vmm.h"
#define HPET_REG_CAP_ID 0x000ULL
#define HPET_REG_CONFIG 0x010ULL
#define HPET_REG_MAIN_CNT 0x0F0ULL
#define ACPI_PM_TMR_HZ 3579545ULL
static volatile u8 *hpet_mmio__ = 0;
static u64 hpet_period_fs__ = 0;
static u64 hpet_freq_hz__ = 0;
static bool is_hpet_64__ = false;
static bool is_hpet_ready__ = false;
static smp_spinlock_t hpet_wrap_lock__ = SMP_SPINLOCK_INIT;
static u32 hpet_last_lo__ = 0;
static u64 hpet_accum64__ = 0;
static u16 pm_tmr_port__ = 0;
static bool is_pm_tmr_32__ = false;
static bool is_pm_tmr_ready__ = false;
static inline u64 hpet__read64(u64 off)
{
    return *(const volatile u64 *)(hpet_mmio__ + off);
}
static inline void hpet__write64(u64 off, u64 val)
{
    *(volatile u64 *)(hpet_mmio__ + off) = val;
}
static u64 hpet__read_main(void)
{
    u64 v = hpet__read64(HPET_REG_MAIN_CNT);
    return is_hpet_64__ ? v : (v & 0xFFFFFFFFULL);
}
static bool is_pm_tmr_ticking(u16 port, bool is_32bit)
{
    u32 mask = is_32bit ? 0xFFFFFFFFU : 0x00FFFFFFU;
    u32 first = inl(port) & mask;
    if (first == mask)
    {
        bool is_all_ones = true;
        for (int i = 0; i < 64; i++)
        {
            if ((inl(port) & mask) != mask)
            {
                is_all_ones = false;
                break;
            }
        }
        if (is_all_ones)
            return false;
    }
    for (int i = 0; i < 200000; i++)
    {
        if ((inl(port) & mask) != first)
            return true;
        __asm__ __volatile__("pause");
    }
    return false;
}
void hpet__init(void)
{
    is_hpet_ready__ = false;
    is_pm_tmr_ready__ = false;
    hpet_mmio__ = 0;
    hpet_period_fs__ = 0;
    hpet_freq_hz__ = 0;
    if (acpi__fetch_pm_tmr(&pm_tmr_port__, &is_pm_tmr_32__))
    {
        if (is_pm_tmr_ticking(pm_tmr_port__, is_pm_tmr_32__))
        {
            is_pm_tmr_ready__ = true;
            serial__puts("kernel: ACPI PM timer ready at port ");
            serial__put_hex(pm_tmr_port__);
            serial__puts(is_pm_tmr_32__ ? " (32-bit)\n" : " (24-bit)\n");
        }
    }
    u64 hpet_phys = acpi__fetch_hpet_addr();
    if (hpet_phys == 0)
        return;
    volatile u8 *va = (volatile u8 *)vmm__map_mmio(hpet_phys, 4096ULL);
    if (!va)
        return;
    hpet_mmio__ = va;
    u64 cap = hpet__read64(HPET_REG_CAP_ID);
    u32 period_fs = (u32)(cap >> 32);
    if (period_fs == 0 || period_fs > 0x05F5E100U)
    {
        hpet_mmio__ = 0;
        return;
    }
    hpet_period_fs__ = (u64)period_fs;
    hpet_freq_hz__ = 1000000000000000ULL / hpet_period_fs__;
    is_hpet_64__ = (cap & (1ULL << 13)) != 0;
    u64 cfg = hpet__read64(HPET_REG_CONFIG);
    cfg &= ~3ULL;
    hpet__write64(HPET_REG_CONFIG, cfg);
    hpet__write64(HPET_REG_MAIN_CNT, 0ULL);
    hpet__write64(HPET_REG_CONFIG, cfg | 1ULL);
    u64 c0 = hpet__read_main();
    bool is_advancing = false;
    for (int i = 0; i < 200000; i++)
    {
        if (hpet__read_main() != c0)
        {
            is_advancing = true;
            break;
        }
        __asm__ __volatile__("pause");
    }
    if (!is_advancing)
    {
        hpet__write64(HPET_REG_CONFIG, cfg);
        hpet_mmio__ = 0;
        return;
    }
    hpet_last_lo__ = (u32)(hpet__read_main() & 0xFFFFFFFFULL);
    hpet_accum64__ = (u64)hpet_last_lo__;
    is_hpet_ready__ = true;
    serial__puts("kernel: HPET initialized (");
    serial__put_dec(hpet_freq_hz__ / 1000000ULL);
    serial__puts(" MHz, ");
    serial__puts(is_hpet_64__ ? "64-bit)\n" : "32-bit)\n");
}
bool is_hpet_active(void)
{
    return is_hpet_ready__;
}
u64 hpet__fetch_freq_hz(void)
{
    return is_hpet_ready__ ? hpet_freq_hz__ : 0ULL;
}
u64 hpet__fetch_counter(void)
{
    if (is_hpet_ready__)
        return hpet__read_main();
    if (is_pm_tmr_ready__)
    {
        u32 mask = is_pm_tmr_32__ ? 0xFFFFFFFFU : 0x00FFFFFFU;
        return (u64)(inl(pm_tmr_port__) & mask);
    }
    return 0ULL;
}
u64 hpet__fetch_ns(void)
{
    if (!is_hpet_ready__ || hpet_period_fs__ == 0 || hpet_freq_hz__ == 0)
        return 0ULL;
    u64 cnt = 0;
    if (is_hpet_64__)
    {
        cnt = hpet__read_main();
    }
    else
    {
        irq_flags_t flags;
        spin_lock_irqsave(&hpet_wrap_lock__, &flags);
        u32 cur_lo = (u32)(hpet__read_main() & 0xFFFFFFFFULL);
        u32 delta = cur_lo - hpet_last_lo__;
        hpet_last_lo__ = cur_lo;
        hpet_accum64__ += (u64)delta;
        cnt = hpet_accum64__;
        spin_unlock_irqrestore(&hpet_wrap_lock__, flags);
    }
    u64 sec = cnt / hpet_freq_hz__;
    u64 rem = cnt % hpet_freq_hz__;
    return (sec * 1000000000ULL) + ((rem * hpet_period_fs__) / 1000000ULL);
}
static u64 hpet__wait_main_us(u64 us)
{
    if (!is_hpet_ready__ || us == 0 || hpet_period_fs__ == 0 || hpet_freq_hz__ == 0)
        return 0ULL;
    u64 sec = us / 1000000ULL;
    u64 rem_us = us % 1000000ULL;
    u64 target_ticks = (sec * hpet_freq_hz__) + (((rem_us * 1000000000ULL) + (hpet_period_fs__ / 2ULL)) / hpet_period_fs__);
    if (target_ticks == 0)
        target_ticks = 1ULL;
    u64 prev = hpet__read_main();
    u64 elapsed = 0;
    u64 stall = 0;
    while (elapsed < target_ticks)
    {
        u64 cur = hpet__read_main();
        u64 delta = is_hpet_64__ ? (cur - prev) : (u64)((u32)cur - (u32)prev);
        if (delta > 0)
        {
            elapsed += delta;
            prev = cur;
            stall = 0;
        }
        else if (++stall > 50000000ULL)
        {
            return 0ULL;
        }
        __asm__ __volatile__("pause");
    }
    u64 done_sec = elapsed / hpet_freq_hz__;
    u64 done_rem = elapsed % hpet_freq_hz__;
    return (done_sec * 1000000ULL) + ((done_rem * hpet_period_fs__) / 1000000000ULL);
}
static u64 pm_tmr__wait_us(u64 us)
{
    if (!is_pm_tmr_ready__ || us == 0)
        return 0ULL;
    u64 target_ticks = (us * ACPI_PM_TMR_HZ + 500000ULL) / 1000000ULL;
    if (target_ticks == 0)
        target_ticks = 1ULL;
    u32 mask = is_pm_tmr_32__ ? 0xFFFFFFFFU : 0x00FFFFFFU;
    u32 prev = inl(pm_tmr_port__) & mask;
    u64 elapsed = 0;
    u64 stall = 0;
    while (elapsed < target_ticks)
    {
        u32 cur = inl(pm_tmr_port__) & mask;
        u32 delta = (cur - prev) & mask;
        if (delta > 0)
        {
            elapsed += (u64)delta;
            prev = cur;
            stall = 0;
        }
        else if (++stall > 50000000ULL)
        {
            return 0ULL;
        }
        __asm__ __volatile__("pause");
    }
    return (elapsed * 1000000ULL) / ACPI_PM_TMR_HZ;
}
u64 hpet__wait_us(u64 us)
{
    if (is_hpet_ready__)
    {
        u64 got = hpet__wait_main_us(us);
        if (got > 0)
            return got;
    }
    if (is_pm_tmr_ready__)
        return pm_tmr__wait_us(us);
    return 0ULL;
}
u64 hpet__calib_wait_us(u64 us, const char **out_src)
{
    if (is_hpet_ready__)
    {
        u64 got = hpet__wait_main_us(us);
        if (got > 0)
        {
            if (out_src)
                *out_src = "HPET";
            return got;
        }
    }
    if (is_pm_tmr_ready__)
    {
        u64 got = pm_tmr__wait_us(us);
        if (got > 0)
        {
            if (out_src)
                *out_src = "ACPI PM Timer";
            return got;
        }
    }
    u32 ms = (u32)((us + 999ULL) / 1000ULL);
    if (ms == 0)
        ms = 1U;
    u64 got = pit__calib_wait_ms(ms);
    if (got > 0 && out_src)
        *out_src = "PIT";
    return got;
}

// end