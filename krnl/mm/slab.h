// slab.h
// last updated: 27/12/2026
#pragma once
#include "types.h"
#include "core/lock.h"
#define SLAB_MAGIC 0x51A8C00151A8C001ULL
#define LARGE_PAGE_MAGIC 0x1A86E0011A86E001ULL
#define VMALLOC_PAGE_MAGIC 0x564D414C50414745ULL
#define SLAB_MIN_SIZE 32
#define SLAB_MAX_SIZE 2048
#define SLAB_CACHE_COUNT 7
struct slab_cache;
struct slab_hdr
{
    u64 magic_;
    struct slab_cache *cache_;
    void *free_list_;
    u32 inuse_;
    u32 cap_;
    struct slab_hdr *next_;
    struct slab_hdr *prev_;
    u64 free_bitmap_[2];
};
struct large_alloc_hdr
{
    u64 magic_;
    u64 page_cnt_;
    u64 user_sz_;
    u64 reserved_;
    u8 pad_[32];
};
struct slab_cache
{
    smp_spinlock_t lock__;
    u32 obj_sz_;
    u32 cap_per_page_;
    const char *name_;
    struct slab_hdr *partial_;
    struct slab_hdr *full_;
    struct slab_hdr *empty_;
    u64 total_allocs_;
    u64 total_frees_;
};
void slab__init(void);
void *malloc_slab(u64 size);
void *malloc_slab_raw(u64 size);
void mfree_slab(void *ptr);
int slab__shrink(int max_pages);
u64 slab__empty_pages(void);
void slab__dump_stats(void);

// end