// apic.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
#define LAPIC_DEFAULT_BASE 0xFEE00000ULL
#define LAPIC_ID 0x020
#define LAPIC_VERSION 0x030
#define LAPIC_TPR 0x080
#define LAPIC_EOI 0x0B0
#define LAPIC_LDR 0x0D0
#define LAPIC_DFR 0x0E0
#define LAPIC_SVR 0x0F0
#define LAPIC_ESR 0x280
#define LAPIC_ICR_LOW 0x300
#define LAPIC_ICR_HIGH 0x310
#define LAPIC_LVT_TIMER 0x320
#define LAPIC_LVT_LINT0 0x350
#define LAPIC_LVT_LINT1 0x360
#define LAPIC_LVT_ERROR 0x370
#define LAPIC_TIMER_INITCNT 0x380
#define LAPIC_TIMER_CURRCNT 0x390
#define LAPIC_TIMER_DIV 0x3E0
#define LAPIC_TIMER_PERIODIC 0x00020000
#define LAPIC_TIMER_MASKED 0x00010000
int apic__init(void);
u32 lapic__fetch(u32 reg);
void lapic__set(u32 reg, u32 val);
u32 lapic__fetch_id(void);
void lapic__send_icr(u32 dest_apic_id, u32 icr_low);
void lapic__eoi(void);
bool is_apic_enabled(void);
bool is_x2apic_enabled(void);
void lapic__enable_msr(void);

// end