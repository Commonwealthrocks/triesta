// pmm.c
// last updated: 07/12/2026
#include "pmm.h"
#include "e820.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
static u8 *pmm_bitmap__ = 0;
static u32 *pmm_refcnt__ = 0;
static u64 pmm_total_pages__ = 0;
static u64 pmm_usable_mem__ = 0;
static u64 pmm_last_page__ = 0;
static u64 pmm_used_pages__ = 0;
static u64 pmm_prot_pages__ = 0x800000ULL / PAGE_SIZE;
static smp_spinlock_t pmm_lock__ = 0;
extern int bcache__shrink(int max_blocks);
// locked ->
static void set_pmm_bit__(u64 page)
{
    pmm_bitmap__[page / 8] |= (1 << (page % 8));
}
// locked ->
static void rm_pmm_bit__(u64 page)
{
    pmm_bitmap__[page / 8] &= ~(1 << (page % 8));
}
static bool is_pmm_bit_set(u64 page)
{
    return (pmm_bitmap__[page / 8] & (1 << (page % 8))) != 0;
}
void pmm__init(void)
{
    pmm_lock__ = 0;
    pmm_last_page__ = 0;
    pmm_usable_mem__ = 0;
    u32 count = *E820_COUNT_PTR;
    struct e820_entry *map = E820_ARRAY_PTR;
    u64 max_addr = 0;
    u64 ceiling = 0x400000000ULL;
    for (u32 i = 0; i < count; i++)
    {
        if (map[i].type_ != E820_USABLE || map[i].base_addr_ >= ceiling)
            continue;
        u64 avail_lim = ceiling - map[i].base_addr_;
        u64 end = (map[i].len_ > avail_lim) ? ceiling : (map[i].base_addr_ + map[i].len_);
        if (end > max_addr)
            max_addr = end;
        pmm_usable_mem__ += (end > map[i].base_addr_) ? (end - map[i].base_addr_) : 0;
    }
    pmm_total_pages__ = max_addr / PAGE_SIZE;
    u64 bitmap_size = (pmm_total_pages__ + 7) / 8;
    u64 refcnt_bytes = pmm_total_pages__ * sizeof(u32);
    u64 bitmap_aligned = (bitmap_size + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
    u64 refcnt_aligned = (refcnt_bytes + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
    u64 meta_size = bitmap_aligned + refcnt_aligned;
    extern char kernel_end[];
    u64 kernel_end_addr = (u64)kernel_end;
    u64 min_base = (kernel_end_addr + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
    if (min_base < 0x200000ULL)
        min_base = 0x200000ULL;
    u64 bitmap_addr = min_base;
    for (u32 i = 0; i < count; i++)
    {
        if (map[i].type_ != E820_USABLE || map[i].base_addr_ >= ceiling)
            continue;
        u64 avail_lim = ceiling - map[i].base_addr_;
        u64 region_end = (map[i].len_ > avail_lim) ? ceiling : (map[i].base_addr_ + map[i].len_);
        u64 cand_start = (map[i].base_addr_ + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
        if (cand_start < min_base)
            cand_start = min_base;
        u64 end_aligned = region_end & ~((u64)PAGE_SIZE - 1);
        if (end_aligned > cand_start && (end_aligned - cand_start) >= meta_size)
        {
            bitmap_addr = cand_start;
            break;
        }
    }
    pmm_bitmap__ = (u8 *)bitmap_addr;
    pmm_refcnt__ = (u32 *)(bitmap_addr + bitmap_aligned);
    u64 meta_end = bitmap_addr + meta_size;
    for (u64 i = 0; i < bitmap_size; i++)
        pmm_bitmap__[i] = 0xFF;
    for (u64 i = 0; i < pmm_total_pages__; i++)
        pmm_refcnt__[i] = 0;
    for (u32 i = 0; i < count; i++)
    {
        if (map[i].type_ != E820_USABLE || map[i].base_addr_ >= ceiling)
            continue;
        u64 start_page = (map[i].base_addr_ + PAGE_SIZE - 1) / PAGE_SIZE;
        u64 avail_lim = ceiling - map[i].base_addr_;
        u64 region_end = (map[i].len_ > avail_lim) ? ceiling : (map[i].base_addr_ + map[i].len_);
        u64 end_page = region_end / PAGE_SIZE;
        for (u64 p = start_page; p < end_page; p++)
            rm_pmm_bit__(p);
    }
    u64 prot_end = 0x800000ULL;
    pmm_prot_pages__ = (prot_end / PAGE_SIZE) + 1;
    if (pmm_prot_pages__ > pmm_total_pages__)
        pmm_prot_pages__ = pmm_total_pages__;
    for (u64 p = 0; p < pmm_prot_pages__; p++)
        set_pmm_bit__(p);
    u64 meta_start_p = bitmap_addr / PAGE_SIZE;
    u64 meta_end_p = meta_end / PAGE_SIZE;
    for (u64 p = meta_start_p; p < meta_end_p && p < pmm_total_pages__; p++)
        set_pmm_bit__(p);
    pmm_used_pages__ = 0;
    for (u64 p = 0; p < pmm_total_pages__; p++)
    {
        if (is_pmm_bit_set(p))
            pmm_used_pages__++;
    }
    pmm_last_page__ = pmm_prot_pages__ < pmm_total_pages__ ? pmm_prot_pages__ : 0;
}
void *pmm__malloc_page(void)
{
    return pmm__malloc_pages(1);
}
void *pmm__malloc_page_raw(void)
{
    return pmm__malloc_pages_raw(1);
}
void *pmm__malloc_pages_raw(int count)
{
    if (count <= 0 || pmm_total_pages__ == 0 || !pmm_refcnt__)
        return 0;
    for (int attempt = 0; attempt < 2; attempt++)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&pmm_lock__, &flags);
        if (count == 1)
        {
            u64 min_word = pmm_prot_pages__ / 64;
            u64 max_words = pmm_total_pages__ / 64;
            u64 found_page = (u64)-1;
            const u64 *words = (const u64 *)pmm_bitmap__;
            if (max_words > min_word)
            {
                u64 span = max_words - min_word;
                u64 start_w = pmm_last_page__ / 64;
                if (start_w < min_word || start_w >= max_words)
                    start_w = min_word;
                for (u64 step = 0; step < span; step++)
                {
                    u64 w = start_w + step;
                    if (w >= max_words)
                        w -= span;
                    u64 inv = ~words[w];
                    if (inv != 0)
                    {
                        u64 cand = w * 64ULL + (u64)__builtin_ctzll(inv);
                        if (cand >= pmm_prot_pages__ && cand < pmm_total_pages__)
                        {
                            found_page = cand;
                            break;
                        }
                    }
                }
            }
            if (found_page == (u64)-1)
            {
                for (u64 p = max_words * 64ULL; p < pmm_total_pages__; p++)
                {
                    if (!is_pmm_bit_set(p))
                    {
                        found_page = p;
                        break;
                    }
                }
            }
            if (found_page != (u64)-1)
            {
                set_pmm_bit__(found_page);
                pmm_refcnt__[found_page] = 1;
                pmm_used_pages__++;
                pmm_last_page__ = found_page + 1;
                if (pmm_last_page__ >= pmm_total_pages__)
                    pmm_last_page__ = pmm_prot_pages__;
                spin_unlock_irqrestore(&pmm_lock__, flags);
                return (void *)(found_page * PAGE_SIZE);
            }
            spin_unlock_irqrestore(&pmm_lock__, flags);
            if (attempt == 0 && bcache__shrink(1 + 16) > 0)
                continue;
            break;
        }
        int consecutive = 0;
        u64 start_page = 0;
        u64 start_search = (pmm_last_page__ < pmm_prot_pages__) ? pmm_prot_pages__ : pmm_last_page__;
        u64 total_span = (pmm_total_pages__ > pmm_prot_pages__) ? (pmm_total_pages__ - pmm_prot_pages__) : 0;
        u64 i = start_search;
        u64 *bm64 = (u64 *)pmm_bitmap__;
        for (u64 scanned = 0; scanned < total_span;)
        {
            if (consecutive == 0 && (i & 63ULL) == 0 && (i + 64ULL) <= pmm_total_pages__ && bm64[i / 64ULL] == ~0ULL)
            {
                i += 64ULL;
                scanned += 64ULL;
                if (i >= pmm_total_pages__)
                    i = pmm_prot_pages__;
                continue;
            }
            if (!is_pmm_bit_set(i))
            {
                if (consecutive == 0)
                    start_page = i;
                consecutive++;
                if (consecutive == count)
                {
                    for (u64 j = start_page; j < start_page + (u64)count; j++)
                    {
                        set_pmm_bit__(j);
                        pmm_refcnt__[j] = 1;
                    }
                    pmm_used_pages__ += (u64)count;
                    pmm_last_page__ = start_page + (u64)count;
                    if (pmm_last_page__ >= pmm_total_pages__)
                        pmm_last_page__ = pmm_prot_pages__;
                    spin_unlock_irqrestore(&pmm_lock__, flags);
                    return (void *)(start_page * PAGE_SIZE);
                }
            }
            else
            {
                consecutive = 0;
            }
            i++;
            scanned++;
            if (i >= pmm_total_pages__)
            {
                i = pmm_prot_pages__;
                consecutive = 0;
            }
        }
        spin_unlock_irqrestore(&pmm_lock__, flags);
        if (attempt == 0 && bcache__shrink(count + 16) > 0)
            continue;
        break;
    }
    return 0;
}
void *pmm__malloc_pages(int count)
{
    void *ptr = pmm__malloc_pages_raw(count);
    if (ptr)
        memset(ptr, 0, (usize)count * PAGE_SIZE);
    return ptr;
}
void pmm__mfree_page(void *ptr)
{
    pmm__mfree_pages(ptr, 1);
}
void pmm__mfree_pages(void *ptr, int count)
{
    if (!ptr || count <= 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&pmm_lock__, &flags);
    u64 page = (u64)ptr / PAGE_SIZE;
    if (page < pmm_total_pages__)
    {
        for (int i = 0; i < count; i++)
        {
            u64 cur = page + (u64)i;
            if (cur < pmm_prot_pages__ || cur >= pmm_total_pages__)
                continue;
            if (!is_pmm_bit_set(cur) || pmm_refcnt__[cur] == 0)
                continue;
            pmm_refcnt__[cur]--;
            if (pmm_refcnt__[cur] == 0)
            {
                rm_pmm_bit__(cur);
                if (pmm_used_pages__ > 0)
                    pmm_used_pages__--;
            }
        }
    }
    spin_unlock_irqrestore(&pmm_lock__, flags);
}
void pmm__inc_ref(u64 paddr)
{
    irq_flags_t flags;
    spin_lock_irqsave(&pmm_lock__, &flags);
    u64 page = paddr / PAGE_SIZE;
    if (page >= pmm_prot_pages__ && page < pmm_total_pages__ && is_pmm_bit_set(page))
    {
        if (pmm_refcnt__[page] < 0xFFFFFFFFU)
            pmm_refcnt__[page]++;
    }
    spin_unlock_irqrestore(&pmm_lock__, flags);
}
u32 pmm__dec_ref(u64 paddr)
{
    irq_flags_t flags;
    spin_lock_irqsave(&pmm_lock__, &flags);
    u64 page = paddr / PAGE_SIZE;
    u32 ret = 0;
    if (page >= pmm_prot_pages__ && page < pmm_total_pages__ && is_pmm_bit_set(page) && pmm_refcnt__[page] > 0)
    {
        ret = --pmm_refcnt__[page];
        if (ret == 0)
        {
            rm_pmm_bit__(page);
            if (pmm_used_pages__ > 0)
                pmm_used_pages__--;
        }
    }
    spin_unlock_irqrestore(&pmm_lock__, flags);
    return ret;
}
u32 pmm__fetch_ref(u64 paddr)
{
    u64 page = paddr / PAGE_SIZE;
    if (page < pmm_total_pages__)
        return __atomic_load_n(&pmm_refcnt__[page], __ATOMIC_ACQUIRE);
    return 0;
}
u64 pmm__fetch_total_mem(void)
{
    return pmm_usable_mem__;
}
u64 pmm__fetch_total_pages(void)
{
    return pmm_total_pages__;
}
u64 pmm__fetch_used_pages(void)
{
    return __atomic_load_n(&pmm_used_pages__, __ATOMIC_RELAXED);
}

// end