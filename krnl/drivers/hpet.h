// hpet.h
// last updated: 14/12/2026
#pragma once
#include "types.h"
void hpet__init(void);
bool is_hpet_active(void);
u64 hpet__fetch_counter(void);
u64 hpet__fetch_ns(void);
u64 hpet__fetch_freq_hz(void);
u64 hpet__wait_us(u64 us);
u64 hpet__calib_wait_us(u64 us, const char **out_src);

// end