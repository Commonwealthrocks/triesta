// mman.h
// last updated: 17/11/2026
#pragma once
#include <sys/syscall.h>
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
#ifdef __cplusplus
extern "C"
{
#endif
    void *mmap(void *addr, unsigned long long length, int prot, int flags, int fd, long long offset);
    int munmap(void *addr, unsigned long long length);
    int mprotect(void *addr, unsigned long long length, int prot);
#ifdef __cplusplus
}
#endif

// end