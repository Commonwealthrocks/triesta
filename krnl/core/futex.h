// futex.h
// last updated: 20/11/2026
#pragma once
#include "types.h"
#define FUTEX_WAIT 0
#define FUTEX_WAKE 1
int futex__wait(u64 uaddr, i32 expected, u64 timeout_ns);
int futex__wake(u64 uaddr, i32 max_wake);

// end