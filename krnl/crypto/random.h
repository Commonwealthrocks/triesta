// random.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
void csprng__init(void);
void csprng__add_entropy(const void *data, u32 len);
void csprng__add_entropy_u64(u64 sample);
void csprng__fetch_bytes(void *buf, u64 len);

// end