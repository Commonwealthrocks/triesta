// tsc.h
// last updated: 14/12/2026
#pragma once
#include "types.h"
void tsc__init(void);
static inline u64 fetch_rdtsc(void)
{
    u32 lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}
u64 tsc__fetch_ns(void);
u64 tsc__fetch_us(void);
void tsc__delay_ns(u64 ns);
void tsc__delay_us(u64 us);
void tsc__delay_ms(u64 ms);
u64 tsc__fetch_khz(void);
bool is_tsc_invariant(void);
bool has_cpu_arat(void);

// end