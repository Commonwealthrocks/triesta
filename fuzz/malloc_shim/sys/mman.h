// mman.h
// last updated: 28/11/2026
#pragma once
#include <stddef.h>
#include <stdint.h>
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define MAP_PRIVATE 0x02
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void *)-1)
void *fz_mmap(void *addr, size_t len, int prot, int flags, int fd, long offset);
int fz_munmap(void *addr, size_t len);

// end