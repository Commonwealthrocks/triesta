// pit.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
void pit__init(u32 freq);
u64 pit__calib_wait_ms(u32 ms);

// end