// mman.h
// last updated: 26/12/2026
#pragma once
#include <stddef.h>
#include <sys/syscall.h>
#include <sys/types.h>
#define PROT_NONE 0x0
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define PROT_EXEC 0x4
#define MAP_SHARED 0x01
#define MAP_PRIVATE 0x02
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FAILED ((void *)-1)
#define MADV_NORMAL 0
#define MADV_RANDOM 1
#define MADV_SEQUENTIAL 2
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#define MADV_FREE 8
#define MREMAP_MAYMOVE 1
#define MREMAP_FIXED 2
#define MCL_CURRENT 1
#define MCL_FUTURE 2
#define MS_ASYNC 1
#define MS_INVALIDATE 2
#define MS_SYNC 4
#ifdef __cplusplus
extern "C"
{
#endif
    void *mmap(void *addr, unsigned long long length, int prot, int flags, int fd, long long offset);
    int munmap(void *addr, unsigned long long length);
    int mprotect(void *addr, unsigned long long length, int prot);
    void *mremap(void *old_address, size_t old_size, size_t new_size, int flags, ...);
    int madvise(void *addr, size_t length, int advice);
    int mlock(const void *addr, size_t len);
    int munlock(const void *addr, size_t len);
    int mlockall(int flags);
    int munlockall(void);
    int msync(void *addr, size_t length, int flags);
    int shm_open(const char *name, int oflag, mode_t mode);
    int shm_unlink(const char *name);
#ifdef __cplusplus
}
#endif

// end