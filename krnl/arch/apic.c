// apic.c
// last updated: 15/12/2026
#include "apic.h"
#include "acpi.h"
#include "tsc.h"
#include "drivers/hpet.h"
#include "drivers/pit.h"
#include "core/io.h"
#include "core/serial.h"
#include "mm/vmm.h"
#define IA32_APIC_BASE_MSR 0x1BU
#define IA32_APIC_BASE_X2APIC (1ULL << 10)
#define IA32_APIC_BASE_ENABLE (1ULL << 11)
#define X2APIC_MSR_BASE 0x800U
static u64 lapic_base__ = LAPIC_DEFAULT_BASE;
static bool is_apic_active__ = false;
static bool is_x2apic_active__ = false;
static bool is_cpu_apic_ok(void)
{
    u32 eax, ebx, ecx, edx;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1U));
    return (edx & (1U << 9)) != 0;
}
static bool is_cpu_x2apic_ok(void)
{
    u32 eax, ebx, ecx, edx;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1U));
    return (ecx & (1U << 21)) != 0;
}
static inline u64 apic__rdmsr(u32 msr)
{
    u32 lo = 0, hi = 0;
    __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((u64)hi << 32) | lo;
}
static inline void apic__wrmsr(u32 msr, u64 val)
{
    u32 lo = (u32)(val & 0xFFFFFFFFU);
    u32 hi = (u32)(val >> 32);
    __asm__ __volatile__("wrmsr" : : "a"(lo), "d"(hi), "c"(msr) : "memory");
}
void lapic__enable_msr(void)
{
    u64 msr = apic__rdmsr(IA32_APIC_BASE_MSR);
    if ((msr & IA32_APIC_BASE_ENABLE) == 0)
    {
        msr |= IA32_APIC_BASE_ENABLE;
        apic__wrmsr(IA32_APIC_BASE_MSR, msr);
    }
    if (is_x2apic_active__ && (msr & IA32_APIC_BASE_X2APIC) == 0)
    {
        msr |= IA32_APIC_BASE_X2APIC;
        apic__wrmsr(IA32_APIC_BASE_MSR, msr);
    }
}
u32 lapic__fetch(u32 reg)
{
    if (is_x2apic_active__)
        return (u32)apic__rdmsr(X2APIC_MSR_BASE + (reg >> 4));
    volatile u32 *addr = (volatile u32 *)(lapic_base__ + reg);
    return *addr;
}
void lapic__set(u32 reg, u32 val)
{
    if (is_x2apic_active__)
    {
        apic__wrmsr(X2APIC_MSR_BASE + (reg >> 4), (u64)val);
        return;
    }
    volatile u32 *addr = (volatile u32 *)(lapic_base__ + reg);
    *addr = val;
}
u32 lapic__fetch_id(void)
{
    if (!is_apic_active__)
        return 0;
    u32 raw = lapic__fetch(LAPIC_ID);
    return is_x2apic_active__ ? raw : ((raw >> 24) & 0xFFU);
}
void lapic__send_icr(u32 dest_apic_id, u32 icr_low)
{
    if (is_x2apic_active__)
    {
        u64 val = ((u64)dest_apic_id << 32) | (u64)icr_low;
        apic__wrmsr(X2APIC_MSR_BASE + (LAPIC_ICR_LOW >> 4), val);
        return;
    }
    for (int spin = 0; spin < 100000; spin++)
    {
        if ((lapic__fetch(LAPIC_ICR_LOW) & (1U << 12)) == 0)
            break;
        __asm__ __volatile__("pause");
    }
    if ((icr_low & 0x000C0000U) == 0)
        lapic__set(LAPIC_ICR_HIGH, dest_apic_id << 24);
    lapic__set(LAPIC_ICR_LOW, icr_low);
}
void lapic__eoi(void)
{
    if (is_apic_active__)
        lapic__set(LAPIC_EOI, 0);
}
bool is_apic_enabled(void)
{
    return is_apic_active__;
}
bool is_x2apic_enabled(void)
{
    return is_x2apic_active__;
}
int apic__init(void)
{
    if (!is_cpu_apic_ok())
    {
        serial__puts("kernel: CPU lacks APIC; falling back to PIT 250Hz\n");
        pit__init(250);
        return 0;
    }
    u64 cur_msr = apic__rdmsr(IA32_APIC_BASE_MSR);
    if ((cur_msr & IA32_APIC_BASE_X2APIC) != 0 || is_cpu_x2apic_ok())
        is_x2apic_active__ = true;
    if (!is_x2apic_active__)
    {
        u64 lapic_phys = acpi__fetch_lapic_addr();
        if (lapic_phys == 0)
            lapic_phys = LAPIC_DEFAULT_BASE;
        void *va = vmm__map_mmio(lapic_phys, 4096ULL);
        lapic_base__ = va ? (u64)va : lapic_phys;
    }
    lapic__enable_msr();
    lapic__set(LAPIC_SVR, 0x1FF);
    lapic__set(LAPIC_TPR, 0);
    lapic__set(LAPIC_TIMER_DIV, 0x3);
    lapic__set(LAPIC_LVT_TIMER, LAPIC_TIMER_MASKED);
    lapic__set(LAPIC_TIMER_INITCNT, 0xFFFFFFFFU);
    const char *cal_src = "default";
    u64 waited_us = hpet__calib_wait_us(10000ULL, &cal_src);
    u32 elapsed_10ms = 0xFFFFFFFFU - lapic__fetch(LAPIC_TIMER_CURRCNT);
    u32 elapsed = 40000;
    if (waited_us > 0 && elapsed_10ms > 0)
    {
        u64 scaled = ((u64)elapsed_10ms * 4000ULL) / waited_us;
        if (scaled >= 1000ULL && scaled <= 0xFFFFFFFFULL)
            elapsed = (u32)scaled;
    }
    lapic__set(LAPIC_LVT_TIMER, LAPIC_TIMER_PERIODIC | 32);
    lapic__set(LAPIC_TIMER_DIV, 0x3);
    lapic__set(LAPIC_TIMER_INITCNT, elapsed);
    outb(0x21, inb(0x21) | 0x01);
    is_apic_active__ = true;
    serial__puts("kernel: Local APIC initialized (");
    serial__puts(is_x2apic_active__ ? "x2APIC, 250Hz via " : "xAPIC, 250Hz via ");
    serial__puts(cal_src ? cal_src : "default");
    serial__puts(", vector 32).\n");
    return 1;
}

// end