// fuzz_malloc_defs.h
// last updated: 28/11/2026
#pragma once
#define malloc fz_malloc
#define free fz_free
#define calloc fz_calloc
#define realloc fz_realloc
#define posix_memalign fz_posix_memalign
#define aligned_alloc fz_aligned_alloc
#define sbrk fz_sbrk
#define mmap fz_mmap
#define munmap fz_munmap
#define sched_yield fz_sched_yield

// end