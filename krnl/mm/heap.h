// heap.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
void heap__init(void);
void *malloc_kern(u64 size);
void mfree_kern(void *ptr);

// end