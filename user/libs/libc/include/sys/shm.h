// shm.h
// last updated: 17/11/2026
#pragma once
#include <sys/syscall.h>
static inline int shm_create(unsigned long long size)
{
    return (int)syscall1(SYS_SHM_CREATE, (long long)size);
}
static inline void *shm_map(int shm_id)
{
    return (void *)syscall1(SYS_SHM_MAP, (long long)shm_id);
}
static inline int shm_destroy(int shm_id)
{
    return (int)syscall1(SYS_SHM_DESTROY, (long long)shm_id);
}

// end