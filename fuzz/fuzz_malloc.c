// fuzz_malloc.c
// last updated: 28/11/2026
#include "fuzz_common.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
void *fz_malloc(unsigned long size);
void fz_free(void *ptr);
void *fz_calloc(unsigned long nmemb, unsigned long size);
void *fz_realloc(void *ptr, unsigned long size);
int fz_posix_memalign(void **memptr, size_t alignment, size_t size);
void *fz_aligned_alloc(size_t alignment, size_t size);
#define SBRK_ARENA_SZ (32UL * 1024UL * 1024UL)
#define MAX_SLOTS 64
#define MAX_MMAPS 64
static uint8_t fz_arena__[SBRK_ARENA_SZ] __attribute__((aligned(4096)));
static size_t fz_brk__ = 0;
struct fz_mmap_rec
{
    void *ptr_;
    size_t len_;
};
static struct fz_mmap_rec fz_mmaps__[MAX_MMAPS];
int fz_sched_yield(void)
{
    return 0;
}
void *fz_sbrk(long long increment)
{
    size_t old = fz_brk__;
    if (increment == 0)
        return fz_arena__ + old;
    if (increment > 0)
    {
        size_t inc = (size_t)increment;
        if (inc > SBRK_ARENA_SZ - old)
            return (void *)-1;
        fz_brk__ = old + inc;
        return fz_arena__ + old;
    }
    size_t dec = (size_t)(-increment);
    if (dec > old)
        return (void *)-1;
    fz_brk__ = old - dec;
    return fz_arena__ + old;
}
void *fz_mmap(void *addr, size_t len, int prot, int flags, int fd, long offset)
{
    (void)addr;
    (void)prot;
    (void)flags;
    (void)fd;
    (void)offset;
    if (len == 0 || len > (16UL * 1024UL * 1024UL))
        return (void *)-1;
    for (int i = 0; i < MAX_MMAPS; i++)
    {
        if (!fz_mmaps__[i].ptr_)
        {
            void *p = NULL;
            if (posix_memalign(&p, 4096, len) != 0 || !p)
                return (void *)-1;
            memset(p, 0, len);
            fz_mmaps__[i].ptr_ = p;
            fz_mmaps__[i].len_ = len;
            return p;
        }
    }
    return (void *)-1;
}
int fz_munmap(void *addr, size_t len)
{
    (void)len;
    for (int i = 0; i < MAX_MMAPS; i++)
    {
        if (fz_mmaps__[i].ptr_ == addr)
        {
            free(fz_mmaps__[i].ptr_);
            fz_mmaps__[i].ptr_ = NULL;
            fz_mmaps__[i].len_ = 0;
            return 0;
        }
    }
    assert(0 && "munmap on unknown pointer");
    return -1;
}
struct fz_slot
{
    uint8_t *ptr_;
    size_t sz_;
    uint8_t tag_;
};
static void fill_tag(uint8_t *p, size_t sz, uint8_t tag)
{
    if (p && sz > 0)
        memset(p, tag, sz);
}
static void verify_tag(const uint8_t *p, size_t sz, uint8_t tag)
{
    if (!p || sz == 0)
        return;
    assert(p[0] == tag);
    assert(p[sz - 1] == tag);
    if (sz > 2)
        assert(p[sz / 2] == tag);
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_malloc", size);
    struct fz_slot slots[MAX_SLOTS];
    memset(slots, 0, sizeof(slots));
    size_t i = 0;
    while (i + 3 <= size)
    {
        uint8_t op = data[i++];
        uint8_t idx = data[i++] % MAX_SLOTS;
        uint32_t raw_sz = data[i++];
        if (i < size && (op & 0x80U))
            raw_sz |= ((uint32_t)data[i++] << 8);
        size_t req = (size_t)(raw_sz % (260U * 1024U));
        uint8_t cmd = op % 6U;
        if (cmd == 0)
        {
            if (slots[idx].ptr_)
            {
                verify_tag(slots[idx].ptr_, slots[idx].sz_, slots[idx].tag_);
                fz_free(slots[idx].ptr_);
                slots[idx].ptr_ = NULL;
            }
            uint8_t *p = (uint8_t *)fz_malloc(req);
            if (p)
            {
                assert(((uintptr_t)p & 15U) == 0);
                uint8_t tag = (uint8_t)((op ^ idx) | 1U);
                fill_tag(p, req, tag);
                slots[idx].ptr_ = p;
                slots[idx].sz_ = req;
                slots[idx].tag_ = tag;
            }
        }
        else if (cmd == 1)
        {
            if (slots[idx].ptr_)
            {
                verify_tag(slots[idx].ptr_, slots[idx].sz_, slots[idx].tag_);
                fz_free(slots[idx].ptr_);
                slots[idx].ptr_ = NULL;
            }
            size_t nmemb = (size_t)((op >> 4) + 1U);
            size_t elem = req / nmemb;
            uint8_t *p = (uint8_t *)fz_calloc(nmemb, elem);
            if (p)
            {
                size_t tot = nmemb * elem;
                if (tot > 0)
                    verify_tag(p, tot, 0);
                uint8_t tag = (uint8_t)(op | 1U);
                fill_tag(p, tot, tag);
                slots[idx].ptr_ = p;
                slots[idx].sz_ = tot;
                slots[idx].tag_ = tag;
            }
        }
        else if (cmd == 2)
        {
            size_t old_sz = slots[idx].sz_;
            if (slots[idx].ptr_)
                verify_tag(slots[idx].ptr_, old_sz, slots[idx].tag_);
            uint8_t *p = (uint8_t *)fz_realloc(slots[idx].ptr_, req);
            if (req == 0)
            {
                slots[idx].ptr_ = NULL;
                slots[idx].sz_ = 0;
            }
            else if (p)
            {
                size_t keep = (old_sz < req) ? old_sz : req;
                if (slots[idx].ptr_ && keep > 0)
                    verify_tag(p, keep, slots[idx].tag_);
                uint8_t tag = (uint8_t)(op ^ 0x5AU);
                fill_tag(p, req, tag);
                slots[idx].ptr_ = p;
                slots[idx].sz_ = req;
                slots[idx].tag_ = tag;
            }
        }
        else if (cmd == 3)
        {
            if (slots[idx].ptr_)
            {
                verify_tag(slots[idx].ptr_, slots[idx].sz_, slots[idx].tag_);
                fz_free(slots[idx].ptr_);
                slots[idx].ptr_ = NULL;
            }
            size_t align = (size_t)1U << (3U + (op % 6U));
            void *p = NULL;
            if (fz_posix_memalign(&p, align, req) == 0 && p)
            {
                assert(((uintptr_t)p & (align - 1U)) == 0);
                uint8_t tag = (uint8_t)(idx ^ 0x33U);
                fill_tag((uint8_t *)p, req, tag);
                slots[idx].ptr_ = (uint8_t *)p;
                slots[idx].sz_ = req;
                slots[idx].tag_ = tag;
            }
        }
        else
        {
            if (slots[idx].ptr_)
            {
                verify_tag(slots[idx].ptr_, slots[idx].sz_, slots[idx].tag_);
                fz_free(slots[idx].ptr_);
                slots[idx].ptr_ = NULL;
                slots[idx].sz_ = 0;
            }
        }
    }
    for (int s = 0; s < MAX_SLOTS; s++)
    {
        if (slots[s].ptr_)
        {
            verify_tag(slots[s].ptr_, slots[s].sz_, slots[s].tag_);
            fz_free(slots[s].ptr_);
        }
    }
    return 0;
}

// end