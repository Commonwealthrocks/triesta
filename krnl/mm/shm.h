// shm.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#define MAX_SHM_REGIONS 32
#define SHM_BASE_VADDR 0x3000000000ULL
#define SHM_SLOT_SIZE 0x10000000ULL
int mk_shm(u64 size);
void *shm__map(int shm_id);
int rm_shm(int shm_id);

// end