// slab.c
// last updated: 27/12/2026
#include "slab.h"
#include "pmm.h"
#include "vmm.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
static struct slab_cache slab_caches__[SLAB_CACHE_COUNT];
static u64 slab_cookie__ = 0x5A1AB19C3D8E7F21ULL;
static const u32 slab_cls_sz__[SLAB_CACHE_COUNT] = {
    32, 64, 128, 256, 512, 1024, 2048};
static const char *slab_cls_names__[SLAB_CACHE_COUNT] = {
    "slab-32", "slab-64", "slab-128", "slab-256", "slab-512", "slab-1024", "slab-2048"};
// locked ->
static void rm_slab_node__(struct slab_hdr **head, struct slab_hdr *slab)
{
    if (slab->prev_)
        slab->prev_->next_ = slab->next_;
    else if (*head == slab)
        *head = slab->next_;
    if (slab->next_)
        slab->next_->prev_ = slab->prev_;
    slab->next_ = 0;
    slab->prev_ = 0;
}
// locked ->
static void mk_slab_node__(struct slab_hdr **head, struct slab_hdr *slab)
{
    slab->prev_ = 0;
    slab->next_ = *head;
    if (*head)
        (*head)->prev_ = slab;
    *head = slab;
}
static inline void *encode_slab_ptr(void *slot, void *next)
{
    return (void *)((u64)next ^ slab_cookie__ ^ ((u64)slot * 0x9E3779B97F4A7C15ULL));
}
static inline void *decode_slab_ptr(void *slot, void *encoded)
{
    return (void *)((u64)encoded ^ slab_cookie__ ^ ((u64)slot * 0x9E3779B97F4A7C15ULL));
}
static inline u32 fetch_slab_off(u32 obj_sz)
{
    return (obj_sz >= 64) ? obj_sz : 64;
}
// locked ->
static struct slab_hdr *mk_slab__(struct slab_cache *cache)
{
    void *page = pmm__malloc_page_raw_flags(PMM_NO_RECLAIM);
    if (!page && is_irq_enabled())
        page = pmm__malloc_page_raw_flags(0U);
    if (!page)
        return 0;
    memset(page, 0, 64);
    struct slab_hdr *slab = (struct slab_hdr *)page;
    slab->magic_ = SLAB_MAGIC;
    slab->cache_ = cache;
    slab->inuse_ = 0;
    slab->cap_ = cache->cap_per_page_;
    slab->next_ = 0;
    slab->prev_ = 0;
    slab->free_bitmap_[0] = 0;
    slab->free_bitmap_[1] = 0;
    u32 start = fetch_slab_off(cache->obj_sz_);
    char *base = (char *)page;
    void *head = 0;
    for (int i = (int)cache->cap_per_page_ - 1; i >= 0; i--)
    {
        slab->free_bitmap_[(u32)i >> 6] |= (1ULL << ((u32)i & 63U));
        void *chunk = (void *)(base + start + (u32)i * cache->obj_sz_);
        *(void **)chunk = encode_slab_ptr(chunk, head);
        head = chunk;
    }
    slab->free_list_ = head;
    return slab;
}
void slab__init(void)
{
    u32 lo = 0, hi = 0;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    u64 tsc_mix = ((u64)hi << 32) | (u64)lo;
    slab_cookie__ ^= tsc_mix ^ (tsc_mix << 17) ^ 0xA5A55A5A12345678ULL;
    if (slab_cookie__ == 0)
        slab_cookie__ = 0x5A1AB19C3D8E7F21ULL;
    for (int i = 0; i < SLAB_CACHE_COUNT; i++)
    {
        u32 size = slab_cls_sz__[i];
        u32 start = fetch_slab_off(size);
        slab_caches__[i].lock__ = SMP_SPINLOCK_INIT;
        slab_caches__[i].obj_sz_ = size;
        slab_caches__[i].cap_per_page_ = (PAGE_SIZE - start) / size;
        slab_caches__[i].name_ = slab_cls_names__[i];
        slab_caches__[i].partial_ = 0;
        slab_caches__[i].full_ = 0;
        slab_caches__[i].empty_ = 0;
        slab_caches__[i].total_allocs_ = 0;
        slab_caches__[i].total_frees_ = 0;
    }
    serial__puts("kernel: O(1) slab allocator initialized (32B - 2048B caches).\n");
}
static void *malloc_slab_ex(u64 size, bool is_raw)
{
    if (size == 0)
        return 0;
    if (size > SLAB_MAX_SIZE)
    {
        if (size > (128ULL * 1024ULL * 1024ULL))
            return 0;
        u64 total = sizeof(struct large_alloc_hdr) + size;
        int pages = (int)((total + PAGE_SIZE - 1) / PAGE_SIZE);
        void *page = 0;
        u64 magic = LARGE_PAGE_MAGIC;
        if (pages == 1)
        {
            page = is_raw ? pmm__malloc_page_raw() : pmm__malloc_page();
        }
        else if (pages <= 128)
        {
            page = is_raw ? pmm__malloc_pages_raw(pages) : pmm__malloc_pages(pages);
            if (!page && is_vmm_vmalloc_ready())
            {
                page = vmm__vmalloc((u64)pages);
                magic = VMALLOC_PAGE_MAGIC;
            }
        }
        else if (is_vmm_vmalloc_ready())
        {
            page = vmm__vmalloc((u64)pages);
            magic = VMALLOC_PAGE_MAGIC;
        }
        else
        {
            page = is_raw ? pmm__malloc_pages_raw(pages) : pmm__malloc_pages(pages);
        }
        if (!page)
            return 0;
        struct large_alloc_hdr *lhdr = (struct large_alloc_hdr *)page;
        lhdr->magic_ = magic;
        lhdr->page_cnt_ = (u64)pages;
        lhdr->user_sz_ = size;
        lhdr->reserved_ = 0;
        return (void *)((char *)page + sizeof(struct large_alloc_hdr));
    }
    int idx = 6;
    for (int i = 0; i < SLAB_CACHE_COUNT; i++)
    {
        if (size <= slab_cls_sz__[i])
        {
            idx = i;
            break;
        }
    }
    struct slab_cache *cache = &slab_caches__[idx];
    irq_flags_t flags;
    spin_lock_irqsave(&cache->lock__, &flags);
    struct slab_hdr *slab = cache->partial_;
    if (!slab)
    {
        slab = cache->empty_;
        if (slab)
        {
            rm_slab_node__(&cache->empty_, slab);
            mk_slab_node__(&cache->partial_, slab);
        }
        else
        {
            // drop cache lock before PMM alloc in case reclaim recurses
            spin_unlock_irqrestore(&cache->lock__, flags);
            struct slab_hdr *fresh = mk_slab__(cache);
            if (!fresh)
                return 0;
            spin_lock_irqsave(&cache->lock__, &flags);
            if (cache->partial_)
            {
                mk_slab_node__(&cache->empty_, fresh);
                slab = cache->partial_;
            }
            else if (cache->empty_)
            {
                mk_slab_node__(&cache->empty_, fresh);
                slab = cache->empty_;
                rm_slab_node__(&cache->empty_, slab);
                mk_slab_node__(&cache->partial_, slab);
            }
            else
            {
                slab = fresh;
                mk_slab_node__(&cache->partial_, slab);
            }
        }
    }
    void *obj = slab->free_list_;
    if (!obj)
    {
        spin_unlock_irqrestore(&cache->lock__, flags);
        return 0;
    }
    void *next_obj = decode_slab_ptr(obj, *(void **)obj);
    u32 start = fetch_slab_off(cache->obj_sz_);
    if (next_obj)
    {
        u64 s_base = (u64)slab;
        if ((u64)next_obj < s_base + start || (u64)next_obj >= s_base + PAGE_SIZE)
        {
            spin_unlock_irqrestore(&cache->lock__, flags);
            return 0;
        }
    }
    u32 slot_idx = (u32)(((u64)obj - (u64)slab - start) / cache->obj_sz_);
    if (slot_idx < 128U)
        slab->free_bitmap_[slot_idx >> 6] &= ~(1ULL << (slot_idx & 63U));
    slab->free_list_ = next_obj;
    slab->inuse_++;
    cache->total_allocs_++;
    if (slab->inuse_ >= slab->cap_)
    {
        rm_slab_node__(&cache->partial_, slab);
        mk_slab_node__(&cache->full_, slab);
    }
    spin_unlock_irqrestore(&cache->lock__, flags);
    return obj;
}
void *malloc_slab(u64 size)
{
    return malloc_slab_ex(size, false);
}
void *malloc_slab_raw(u64 size)
{
    return malloc_slab_ex(size, true);
}
void mfree_slab(void *ptr)
{
    if (!ptr)
        return;
    u64 page_addr = (u64)ptr & ~0xFFFULL;
    u64 magic = __atomic_load_n((volatile u64 *)page_addr, __ATOMIC_ACQUIRE);
    if (magic == LARGE_PAGE_MAGIC || magic == VMALLOC_PAGE_MAGIC)
    {
        if (ptr != (void *)(page_addr + sizeof(struct large_alloc_hdr)))
            return;
        struct large_alloc_hdr *lhdr = (struct large_alloc_hdr *)page_addr;
        u64 expected = magic;
        if (!__atomic_compare_exchange_n(&lhdr->magic_, &expected, 0ULL, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            return;
        u64 pages = lhdr->page_cnt_;
        if (pages > 0 && pages <= 32769ULL)
        {
            if (magic == VMALLOC_PAGE_MAGIC)
                vmm__vfree((void *)page_addr, pages);
            else
                pmm__mfree_pages((void *)page_addr, (int)pages);
        }
        return;
    }
    if (magic != SLAB_MAGIC)
        return;
    struct slab_hdr *slab = (struct slab_hdr *)page_addr;
    struct slab_cache *cache = __atomic_load_n(&slab->cache_, __ATOMIC_ACQUIRE);
    if (!cache || cache < &slab_caches__[0] || cache >= &slab_caches__[SLAB_CACHE_COUNT])
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&cache->lock__, &flags);
    if (slab->magic_ != SLAB_MAGIC || slab->cache_ != cache)
        goto out;
    u32 start = fetch_slab_off(cache->obj_sz_);
    u64 off = (u64)ptr - page_addr;
    if (off < start || ((off - start) % cache->obj_sz_) != 0)
        goto out;
    u32 slot_idx = (u32)((off - start) / cache->obj_sz_);
    if (slot_idx >= slab->cap_ || slot_idx >= 128U)
        goto out;
    u64 bit = 1ULL << (slot_idx & 63U);
    if (slab->free_bitmap_[slot_idx >> 6] & bit)
        goto out;
    slab->free_bitmap_[slot_idx >> 6] |= bit;
    *(void **)ptr = encode_slab_ptr(ptr, slab->free_list_);
    slab->free_list_ = ptr;
    if (slab->inuse_ > 0)
        slab->inuse_--;
    cache->total_frees_++;
    if (slab->inuse_ == slab->cap_ - 1)
    {
        rm_slab_node__(&cache->full_, slab);
        mk_slab_node__(&cache->partial_, slab);
    }
    if (slab->inuse_ == 0)
    {
        rm_slab_node__(&cache->partial_, slab);
        int empty_cnt = 0;
        for (struct slab_hdr *s = cache->empty_; s; s = s->next_)
            empty_cnt++;
        if (empty_cnt < 2)
        {
            mk_slab_node__(&cache->empty_, slab);
        }
        else
        {
            __atomic_store_n(&slab->magic_, 0ULL, __ATOMIC_RELEASE);
            spin_unlock_irqrestore(&cache->lock__, flags);
            pmm__mfree_page((void *)slab);
            return;
        }
    }
out:
    spin_unlock_irqrestore(&cache->lock__, flags);
}
int slab__shrink(int max_pages)
{
    if (max_pages <= 0)
        return 0;
    int freed = 0;
    for (int i = 0; i < SLAB_CACHE_COUNT && freed < max_pages; i++)
    {
        struct slab_cache *c = &slab_caches__[i];
        struct slab_hdr *reap_head = 0;
        irq_flags_t flags = irq_save();
        if (!smp__trylock(&c->lock__))
        {
            irq_restore(flags);
            continue;
        }
        while (c->empty_ && freed < max_pages)
        {
            struct slab_hdr *s = c->empty_;
            rm_slab_node__(&c->empty_, s);
            __atomic_store_n(&s->magic_, 0ULL, __ATOMIC_RELEASE);
            s->next_ = reap_head;
            reap_head = s;
            freed++;
        }
        spin_unlock_irqrestore(&c->lock__, flags);
        while (reap_head)
        {
            struct slab_hdr *s = reap_head;
            reap_head = s->next_;
            pmm__mfree_page((void *)s);
        }
    }
    return freed;
}
u64 slab__empty_pages(void)
{
    u64 total = 0;
    for (int i = 0; i < SLAB_CACHE_COUNT; i++)
    {
        struct slab_cache *c = &slab_caches__[i];
        irq_flags_t flags = irq_save();
        if (!smp__trylock(&c->lock__))
        {
            irq_restore(flags);
            continue;
        }
        for (struct slab_hdr *s = c->empty_; s; s = s->next_)
            total++;
        spin_unlock_irqrestore(&c->lock__, flags);
    }
    return total;
}
void slab__dump_stats(void)
{
    serial__puts("slab allocator\n");
    for (int i = 0; i < SLAB_CACHE_COUNT; i++)
    {
        struct slab_cache *c = &slab_caches__[i];
        int partial_cnt = 0, full_cnt = 0, empty_cnt = 0;
        for (struct slab_hdr *s = c->partial_; s; s = s->next_)
            partial_cnt++;
        for (struct slab_hdr *s = c->full_; s; s = s->next_)
            full_cnt++;
        for (struct slab_hdr *s = c->empty_; s; s = s->next_)
            empty_cnt++;
        serial__puts("  cache: ");
        serial__puts(c->name_);
        serial__puts(" | obj_size: ");
        serial__put_hex(c->obj_sz_);
        serial__puts(" | partial: ");
        serial__put_hex((u64)partial_cnt);
        serial__puts(" | full: ");
        serial__put_hex((u64)full_cnt);
        serial__puts(" | empty: ");
        serial__put_hex((u64)empty_cnt);
        serial__puts("\n");
    }
}

// end