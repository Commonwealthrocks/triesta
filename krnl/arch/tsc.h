// tsc.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
void tsc__init(void);
// i know
// i know
// i know
static inline u64 fetch_rdtsc(void)
{
    u32 lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}
u64 tsc__fetch_ns(void);
u64 tsc__fetch_us(void);
void tsc__delay_ns(u64 ns);
u64 tsc__fetch_khz(void);

// end