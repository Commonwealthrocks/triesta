// apic.c
// last updated: 14/12/2026
#include "apic.h"
#include "acpi.h"
#include "tsc.h"
#include "drivers/hpet.h"
#include "drivers/pit.h"
#include "core/io.h"
#include "core/serial.h"
#include "mm/vmm.h"
#define IA32_APIC_BASE_MSR 0x1B
#define IA32_APIC_BASE_ENABLE (1ULL << 11)
static u64 lapic_base__ = LAPIC_DEFAULT_BASE;
static bool is_apic_active__ = false;
static bool is_cpu_apic_ok(void)
{
    u32 eax, ebx, ecx, edx;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
    return (edx & (1U << 9)) != 0;
}
void lapic__enable_msr(void)
{
    u32 lo, hi;
    __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(IA32_APIC_BASE_MSR));
    u64 msr = ((u64)hi << 32) | lo;
    msr |= IA32_APIC_BASE_ENABLE;
    lo = (u32)(msr & 0xFFFFFFFFU);
    hi = (u32)(msr >> 32);
    __asm__ __volatile__("wrmsr" : : "a"(lo), "d"(hi), "c"(IA32_APIC_BASE_MSR));
}
u32 lapic__fetch(u32 reg)
{
    volatile u32 *addr = (volatile u32 *)(lapic_base__ + reg);
    return *addr;
}
void lapic__set(u32 reg, u32 val)
{
    volatile u32 *addr = (volatile u32 *)(lapic_base__ + reg);
    *addr = val;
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
int apic__init(void)
{
    if (!is_cpu_apic_ok())
    {
        serial__puts("kernel: CPU lacks APIC; falling back to PIT 250Hz\n");
        pit__init(250);
        return 0;
    }
    u64 lapic_phys = acpi__fetch_lapic_addr();
    if (lapic_phys == 0)
        lapic_phys = LAPIC_DEFAULT_BASE;
    void *va = vmm__map_mmio(lapic_phys, 4096ULL);
    lapic_base__ = va ? (u64)va : lapic_phys;
    lapic__enable_msr();
    lapic__set(LAPIC_SVR, 0x1FF);
    lapic__set(LAPIC_TPR, 0);
    // calibrate 250hz (4ms) timer via hpet, acpi pm timer, or pit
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
    // mask legacy 8259 pic irq0 so lapic drives vector 32 alone
    outb(0x21, inb(0x21) | 0x01);
    is_apic_active__ = true;
    serial__puts("kernel: Local APIC initialized (250Hz via ");
    serial__puts(cal_src ? cal_src : "default");
    serial__puts(", vector 32).\n");
    return 1;
}

// end