// shm.h
// last updated: 28/11/2026
#pragma once
#include <sys/syscall.h>
static __inline__ int shm_create(unsigned long long size)
{
    return (int)syscall1(SYS_SHM_CREATE, (long long)size);
}
static __inline__ void *shm_map(int shm_id)
{
    return (void *)syscall1(SYS_SHM_MAP, (long long)shm_id);
}
static __inline__ int shm_destroy(int shm_id)
{
    return (int)syscall1(SYS_SHM_DESTROY, (long long)shm_id);
}

// end