// pmm.c
// last updated: 27/12/2026
#include "pmm.h"
#include "e820.h"
#include "arch/smp.h"
#include "core/lock.h"
#include "core/serial.h"
#include "dlib/string.h"
#define PMM_MAG_CAP 64
#define PMM_MAG_BATCH 24
#define PMM_MAG_DRAIN 32
static u8 *pmm_bitmap__ = 0;
static u32 *pmm_refcnt__ = 0;
static u64 pmm_total_pages__ = 0;
static u64 pmm_alloc_limit__ = 0;
static u64 pmm_usable_mem__ = 0;
static u64 pmm_last_page__ = 0;
static u64 pmm_contig_last__ = 0;
static u64 pmm_dma32_last__ = 0;
static u64 pmm_used_pages__ = 0;
static u64 pmm_prot_pages__ = 0x800000ULL / PAGE_SIZE;
static u64 pmm_low_watermark__ = 512ULL;
static volatile u64 pmm_reclaimed_pages__ = 0;
static smp_spinlock_t pmm_lock__ = 0;
static bool is_pmm_mag_ready__ = false;
static volatile i32 pmm_in_reclaim__ = 0;
extern int bcache__shrink_ex(int max_blocks, bool allow_dirty_io);
extern int page_cache__shrink(int max_pages);
extern int slab__shrink(int max_pages);
extern int elf__exec_cache_shrink(int max_pages);
extern int elf__dyn_cache_shrink(int max_pages);
extern int ext4__pcache_shrink(void);
extern int task__oom_kill_largest(void);
static int pmm__drain_local_mag(void);
static u64 pmm__calc_low_watermark(u64 limit_pages)
{
    u64 wm = limit_pages / 32ULL;
    if (wm < 512ULL)
        wm = 512ULL;
    if (wm > 4096ULL)
        wm = 4096ULL;
    if (limit_pages > 256ULL && wm > limit_pages / 4ULL)
        wm = limit_pages / 4ULL;
    return wm;
}
static int pmm__reclaim_caches(int target_pages, bool allow_dirty_io)
{
    if (target_pages <= 0)
        return 0;
    int freed = pmm__drain_local_mag();
    if (freed < target_pages)
        freed += page_cache__shrink(target_pages - freed);
    if (freed < target_pages)
        freed += bcache__shrink_ex(target_pages - freed, false);
    if (freed < target_pages)
        freed += slab__shrink(target_pages - freed);
    if (freed < target_pages)
        freed += elf__exec_cache_shrink(target_pages - freed);
    if (freed < target_pages)
        freed += elf__dyn_cache_shrink(target_pages - freed);
    if (allow_dirty_io && freed < target_pages)
        freed += ext4__pcache_shrink();
    if (allow_dirty_io && freed < target_pages)
        freed += bcache__shrink_ex(target_pages - freed, true);
    if (freed > 0)
        __atomic_add_fetch(&pmm_reclaimed_pages__, (u64)freed, __ATOMIC_RELAXED);
    return freed;
}
static void pmm__soft_reclaim(u32 alloc_flags)
{
    if ((alloc_flags & PMM_NO_RECLAIM) != 0)
        return;
    if (!is_irq_enabled())
        return;
    if (pmm__fetch_free_pages() >= __atomic_load_n(&pmm_low_watermark__, __ATOMIC_RELAXED))
        return;
    if (__atomic_exchange_n(&pmm_in_reclaim__, 1, __ATOMIC_ACQ_REL) != 0)
        return;
    (void)pmm__reclaim_caches(32, false);
    __atomic_store_n(&pmm_in_reclaim__, 0, __ATOMIC_RELEASE);
}
static int pmm__try_reclaim(int pages, u32 alloc_flags, irq_flags_t entry_rflags)
{
    if ((alloc_flags & PMM_NO_RECLAIM) != 0)
        return 0;
    if ((entry_rflags & 0x200ULL) == 0)
        return 0;
    if (__atomic_exchange_n(&pmm_in_reclaim__, 1, __ATOMIC_ACQ_REL) != 0)
        return 0;
    int freed = pmm__reclaim_caches(pages, true);
    if (freed == 0)
        task__oom_kill_largest();
    __atomic_store_n(&pmm_in_reclaim__, 0, __ATOMIC_RELEASE);
    return freed;
}
void pmm__set_high_mem_ready(u64 mapped_bytes)
{
    u64 limit = mapped_bytes / PAGE_SIZE;
    if (limit > pmm_total_pages__)
        limit = pmm_total_pages__;
    if (limit > pmm_alloc_limit__)
    {
        __atomic_store_n(&pmm_alloc_limit__, limit, __ATOMIC_RELEASE);
        __atomic_store_n(&pmm_low_watermark__, pmm__calc_low_watermark(limit), __ATOMIC_RELEASE);
    }
}
void pmm__enable_magazines(void)
{
    __atomic_store_n(&is_pmm_mag_ready__, true, __ATOMIC_RELEASE);
}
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
    pmm_dma32_last__ = 0;
    pmm_usable_mem__ = 0;
    u32 count = *E820_COUNT_PTR;
    struct e820_entry *map = E820_ARRAY_PTR;
    if (*(const volatile u32 *)0x090C == BOOT_EXT_MAGIC &&
        BOOT_EXT_INFO_PTR->version_ >= 1U &&
        BOOT_EXT_INFO_PTR->ext_e820_phys_ != 0 &&
        BOOT_EXT_INFO_PTR->ext_e820_phys_ < 0x100000000ULL &&
        BOOT_EXT_INFO_PTR->ext_e820_cnt_ > 0)
    {
        count = BOOT_EXT_INFO_PTR->ext_e820_cnt_;
        if (count > BOOT_E820_EXT_MAX)
            count = BOOT_E820_EXT_MAX;
        map = (struct e820_entry *)BOOT_EXT_INFO_PTR->ext_e820_phys_;
    }
    u64 map_start = (u64)map;
    u64 map_end = map_start + (u64)count * sizeof(struct e820_entry);
    u64 max_addr = 0;
    u64 ceiling = 0x400000000ULL;
    u64 meta_ceiling = 0x100000000ULL;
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
    u64 bitmap_addr = 0;
    bool has_meta = false;
    for (u32 i = 0; i < count; i++)
    {
        if (map[i].type_ != E820_USABLE || map[i].base_addr_ >= meta_ceiling)
            continue;
        u64 avail_lim = meta_ceiling - map[i].base_addr_;
        u64 region_end = (map[i].len_ > avail_lim) ? meta_ceiling : (map[i].base_addr_ + map[i].len_);
        u64 cand_start = (map[i].base_addr_ + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
        if (cand_start < min_base)
            cand_start = min_base;
        u64 end_aligned = region_end & ~((u64)PAGE_SIZE - 1);
        if (cand_start < map_end && cand_start <= ~0ULL - meta_size && cand_start + meta_size > map_start)
            cand_start = (map_end + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
        if (end_aligned > cand_start && (end_aligned - cand_start) >= meta_size)
        {
            bitmap_addr = cand_start;
            has_meta = true;
            break;
        }
    }
    if (!has_meta)
    {
        serial__puts("pmm: fatal: no usable < 4 GiBs region for metadata\n");
        for (;;)
            __asm__ __volatile__("cli; hlt");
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
        for (u64 p = start_page; p < end_page && p < pmm_total_pages__; p++)
            rm_pmm_bit__(p);
    }
    // re-reserve any non-usable e820 ranges overlapping usable entries
    for (u32 i = 0; i < count; i++)
    {
        if (map[i].type_ == E820_USABLE || map[i].len_ == 0 || map[i].base_addr_ >= ceiling)
            continue;
        u64 start_page = map[i].base_addr_ / PAGE_SIZE;
        u64 avail_lim = ceiling - map[i].base_addr_;
        u64 region_end = (map[i].len_ > avail_lim) ? ceiling : (map[i].base_addr_ + map[i].len_);
        u64 end_page = (region_end + PAGE_SIZE - 1) / PAGE_SIZE;
        if (end_page > pmm_total_pages__)
            end_page = pmm_total_pages__;
        for (u64 p = start_page; p < end_page; p++)
            set_pmm_bit__(p);
    }
    u64 prot_end = (min_base > 0x800000ULL) ? min_base : 0x800000ULL;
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
    u64 low4g_pages = 0x100000000ULL / PAGE_SIZE;
    pmm_alloc_limit__ = (pmm_total_pages__ < low4g_pages) ? pmm_total_pages__ : low4g_pages;
    pmm_low_watermark__ = pmm__calc_low_watermark(pmm_alloc_limit__);
    pmm_last_page__ = pmm_prot_pages__ < pmm_alloc_limit__ ? pmm_prot_pages__ : 0;
    pmm_contig_last__ = pmm_last_page__;
    pmm_dma32_last__ = pmm_last_page__;
}
// locked: caller holds pmm_lock__ ->
static int pmm__bitmap_take_batch__(u64 *out_pages, int want)
{
    int got = 0;
    u64 limit_pages = __atomic_load_n(&pmm_alloc_limit__, __ATOMIC_ACQUIRE);
    u64 min_word = pmm_prot_pages__ / 64ULL;
    u64 max_words = limit_pages / 64ULL;
    u64 *words = (u64 *)pmm_bitmap__;
    if (max_words > min_word)
    {
        u64 span = max_words - min_word;
        u64 start_w = pmm_last_page__ / 64ULL;
        if (start_w < min_word || start_w >= max_words)
            start_w = min_word;
        for (u64 step = 0; step < span && got < want; step++)
        {
            u64 w = start_w + step;
            if (w >= max_words)
                w -= span;
            u64 inv = ~words[w];
            while (inv != 0 && got < want)
            {
                u64 bit = (u64)__builtin_ctzll(inv);
                u64 cand = w * 64ULL + bit;
                inv &= (inv - 1ULL);
                if (cand >= pmm_prot_pages__ && cand < limit_pages)
                {
                    words[w] |= (1ULL << bit);
                    __atomic_store_n(&pmm_refcnt__[cand], 0U, __ATOMIC_RELAXED);
                    out_pages[got++] = cand;
                    pmm_last_page__ = cand + 1ULL;
                }
            }
        }
    }
    if (got < want)
    {
        for (u64 p = max_words * 64ULL; p < limit_pages && got < want; p++)
        {
            if (p >= pmm_prot_pages__ && !is_pmm_bit_set(p))
            {
                set_pmm_bit__(p);
                __atomic_store_n(&pmm_refcnt__[p], 0U, __ATOMIC_RELAXED);
                out_pages[got++] = p;
                pmm_last_page__ = p + 1ULL;
            }
        }
    }
    if (pmm_last_page__ >= limit_pages)
        pmm_last_page__ = pmm_prot_pages__;
    return got;
}
static void pmm__bitmap_put_batch(const u64 *pages, int cnt)
{
    if (cnt <= 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&pmm_lock__, &flags);
    for (int i = 0; i < cnt; i++)
    {
        u64 p = pages[i];
        if (p >= pmm_prot_pages__ && p < pmm_total_pages__)
            rm_pmm_bit__(p);
    }
    spin_unlock_irqrestore(&pmm_lock__, flags);
}
static int pmm__drain_local_mag(void)
{
    if (!__atomic_load_n(&is_pmm_mag_ready__, __ATOMIC_ACQUIRE))
        return 0;
    u64 tmp[PMM_MAG_CAP];
    int cnt = 0;
    irq_flags_t f = irq_save();
    struct per_cpu *cpu = smp__fetch_cur_cpu();
    if (cpu && cpu->pmm_mag_cnt_ > 0)
    {
        cnt = cpu->pmm_mag_cnt_;
        if (cnt > PMM_MAG_CAP)
            cnt = PMM_MAG_CAP;
        for (int i = 0; i < cnt; i++)
            tmp[i] = cpu->pmm_mag_[i];
        cpu->pmm_mag_cnt_ = 0;
    }
    irq_restore(f);
    if (cnt > 0)
        pmm__bitmap_put_batch(tmp, cnt);
    return cnt;
}
static void pmm__push_free_page(u64 page)
{
    if (!__atomic_load_n(&is_pmm_mag_ready__, __ATOMIC_ACQUIRE) ||
        pmm__fetch_free_pages() < __atomic_load_n(&pmm_low_watermark__, __ATOMIC_RELAXED))
    {
        pmm__bitmap_put_batch(&page, 1);
        return;
    }
    u64 spill[PMM_MAG_DRAIN];
    int spill_cnt = 0;
    irq_flags_t f = irq_save();
    struct per_cpu *cpu = smp__fetch_cur_cpu();
    if (cpu)
    {
        if (cpu->pmm_mag_cnt_ >= PMM_MAG_CAP)
        {
            int take = PMM_MAG_DRAIN;
            if (take > cpu->pmm_mag_cnt_)
                take = cpu->pmm_mag_cnt_;
            int keep = cpu->pmm_mag_cnt_ - take;
            for (int i = 0; i < take; i++)
                spill[i] = cpu->pmm_mag_[keep + i];
            cpu->pmm_mag_cnt_ = keep;
            spill_cnt = take;
        }
        cpu->pmm_mag_[cpu->pmm_mag_cnt_++] = page;
        irq_restore(f);
        if (spill_cnt > 0)
            pmm__bitmap_put_batch(spill, spill_cnt);
        return;
    }
    irq_restore(f);
    pmm__bitmap_put_batch(&page, 1);
}
void *pmm__malloc_page_flags(u32 alloc_flags)
{
    void *ptr = pmm__malloc_page_raw_flags(alloc_flags);
    if (ptr)
        memset(ptr, 0, PAGE_SIZE);
    return ptr;
}
void *pmm__malloc_page(void)
{
    return pmm__malloc_page_flags(0U);
}
void *pmm__malloc_page_raw_flags(u32 alloc_flags)
{
    if (pmm_total_pages__ == 0 || !pmm_refcnt__)
        return 0;
    pmm__soft_reclaim(alloc_flags);
    if (__atomic_load_n(&is_pmm_mag_ready__, __ATOMIC_ACQUIRE))
    {
        irq_flags_t f = irq_save();
        struct per_cpu *cpu = smp__fetch_cur_cpu();
        if (cpu && cpu->pmm_mag_cnt_ > 0)
        {
            u64 page = cpu->pmm_mag_[--cpu->pmm_mag_cnt_];
            irq_restore(f);
            __atomic_store_n(&pmm_refcnt__[page], 1U, __ATOMIC_RELEASE);
            __atomic_add_fetch(&pmm_used_pages__, 1ULL, __ATOMIC_RELAXED);
            return (void *)(page * PAGE_SIZE);
        }
        irq_restore(f);
        bool is_low_mem = (pmm__fetch_free_pages() < __atomic_load_n(&pmm_low_watermark__, __ATOMIC_RELAXED));
        int want_batch = is_low_mem ? 1 : PMM_MAG_BATCH;
        u64 batch[PMM_MAG_BATCH];
        int got = 0;
        for (int attempt = 0; attempt < 2; attempt++)
        {
            irq_flags_t flags;
            spin_lock_irqsave(&pmm_lock__, &flags);
            got = pmm__bitmap_take_batch__(batch, want_batch);
            spin_unlock_irqrestore(&pmm_lock__, flags);
            if (got > 0)
                break;
            if (attempt == 0 && pmm__try_reclaim(PMM_MAG_BATCH + 32, alloc_flags, flags) > 0)
                continue;
            break;
        }
        if (got <= 0)
            return 0;
        u64 ret_page = batch[0];
        int extra = got - 1;
        if (extra > 0)
        {
            u64 overflow[PMM_MAG_BATCH];
            int ov_cnt = 0;
            f = irq_save();
            cpu = smp__fetch_cur_cpu();
            for (int i = 0; i < extra; i++)
            {
                if (cpu && cpu->pmm_mag_cnt_ < PMM_MAG_CAP)
                    cpu->pmm_mag_[cpu->pmm_mag_cnt_++] = batch[1 + i];
                else
                    overflow[ov_cnt++] = batch[1 + i];
            }
            irq_restore(f);
            if (ov_cnt > 0)
                pmm__bitmap_put_batch(overflow, ov_cnt);
        }
        __atomic_store_n(&pmm_refcnt__[ret_page], 1U, __ATOMIC_RELEASE);
        __atomic_add_fetch(&pmm_used_pages__, 1ULL, __ATOMIC_RELAXED);
        return (void *)(ret_page * PAGE_SIZE);
    }
    return pmm__malloc_pages_raw_flags(1, alloc_flags);
}
void *pmm__malloc_page_raw(void)
{
    return pmm__malloc_page_raw_flags(0U);
}
void *pmm__malloc_pages_raw_flags(int count, u32 alloc_flags)
{
    if (count <= 0 || pmm_total_pages__ == 0 || !pmm_refcnt__)
        return 0;
    if (count == 1 && __atomic_load_n(&is_pmm_mag_ready__, __ATOMIC_ACQUIRE))
        return pmm__malloc_page_raw_flags(alloc_flags);
    for (int attempt = 0; attempt < 2; attempt++)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&pmm_lock__, &flags);
        if (count == 1)
        {
            u64 one = 0;
            if (pmm__bitmap_take_batch__(&one, 1) == 1)
            {
                __atomic_store_n(&pmm_refcnt__[one], 1U, __ATOMIC_RELEASE);
                __atomic_add_fetch(&pmm_used_pages__, 1ULL, __ATOMIC_RELAXED);
                spin_unlock_irqrestore(&pmm_lock__, flags);
                return (void *)(one * PAGE_SIZE);
            }
            spin_unlock_irqrestore(&pmm_lock__, flags);
            if (attempt == 0 && (pmm__drain_local_mag() > 0 || pmm__try_reclaim(1 + 16, alloc_flags, flags) > 0))
                continue;
            break;
        }
        u64 limit_pages = __atomic_load_n(&pmm_alloc_limit__, __ATOMIC_ACQUIRE);
        int consecutive = 0;
        u64 start_page = 0;
        u64 start_search = (pmm_contig_last__ < pmm_prot_pages__ || pmm_contig_last__ >= limit_pages) ? pmm_prot_pages__ : pmm_contig_last__;
        u64 total_span = (limit_pages > pmm_prot_pages__) ? (limit_pages - pmm_prot_pages__) : 0;
        u64 i = start_search;
        u64 *bm64 = (u64 *)pmm_bitmap__;
        for (u64 scanned = 0; scanned < total_span;)
        {
            if (consecutive == 0 && (i & 63ULL) == 0 && (i + 64ULL) <= limit_pages)
            {
                u64 f = ~bm64[i / 64ULL];
                if (f == 0ULL || ((f & (f >> 1)) == 0ULL && !(f & (1ULL << 63))))
                {
                    i += 64ULL;
                    scanned += 64ULL;
                    if (i >= limit_pages)
                        i = pmm_prot_pages__;
                    continue;
                }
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
                        __atomic_store_n(&pmm_refcnt__[j], 1U, __ATOMIC_RELEASE);
                    }
                    __atomic_add_fetch(&pmm_used_pages__, (u64)count, __ATOMIC_RELAXED);
                    pmm_contig_last__ = start_page + (u64)count;
                    if (pmm_contig_last__ >= limit_pages)
                        pmm_contig_last__ = pmm_prot_pages__;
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
            if (i >= limit_pages)
            {
                i = pmm_prot_pages__;
                consecutive = 0;
            }
        }
        spin_unlock_irqrestore(&pmm_lock__, flags);
        if (attempt == 0 && (pmm__drain_local_mag() > 0 || pmm__try_reclaim(count + 16, alloc_flags, flags) > 0))
            continue;
        break;
    }
    return 0;
}
void *pmm__malloc_pages_raw(int count)
{
    return pmm__malloc_pages_raw_flags(count, 0U);
}
void *pmm__malloc_pages_flags(int count, u32 alloc_flags)
{
    void *ptr = pmm__malloc_pages_raw_flags(count, alloc_flags);
    if (ptr)
        memset(ptr, 0, (usize)count * PAGE_SIZE);
    return ptr;
}
void *pmm__malloc_pages(int count)
{
    return pmm__malloc_pages_flags(count, 0U);
}
void *pmm__malloc_dma32_raw_flags(int count, u32 alloc_flags)
{
    if (count <= 0 || pmm_total_pages__ == 0 || !pmm_refcnt__)
        return 0;
    for (int attempt = 0; attempt < 2; attempt++)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&pmm_lock__, &flags);
        u64 dma_lim = __atomic_load_n(&pmm_alloc_limit__, __ATOMIC_ACQUIRE);
        u64 low4g = 0x100000000ULL / PAGE_SIZE;
        if (dma_lim > low4g)
            dma_lim = low4g;
        int consecutive = 0;
        u64 start_page = 0;
        u64 start_search = (pmm_dma32_last__ < pmm_prot_pages__ || pmm_dma32_last__ >= dma_lim) ? pmm_prot_pages__ : pmm_dma32_last__;
        u64 total_span = (dma_lim > pmm_prot_pages__) ? (dma_lim - pmm_prot_pages__) : 0;
        u64 i = start_search;
        u64 *bm64 = (u64 *)pmm_bitmap__;
        for (u64 scanned = 0; scanned < total_span;)
        {
            if (consecutive == 0 && (i & 63ULL) == 0 && (i + 64ULL) <= dma_lim && bm64[i / 64ULL] == ~0ULL)
            {
                i += 64ULL;
                scanned += 64ULL;
                if (i >= dma_lim)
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
                        __atomic_store_n(&pmm_refcnt__[j], 1U, __ATOMIC_RELEASE);
                    }
                    __atomic_add_fetch(&pmm_used_pages__, (u64)count, __ATOMIC_RELAXED);
                    pmm_dma32_last__ = start_page + (u64)count;
                    if (pmm_dma32_last__ >= dma_lim)
                        pmm_dma32_last__ = pmm_prot_pages__;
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
            if (i >= dma_lim)
            {
                i = pmm_prot_pages__;
                consecutive = 0;
            }
        }
        spin_unlock_irqrestore(&pmm_lock__, flags);
        if (attempt == 0 && (pmm__drain_local_mag() > 0 || pmm__try_reclaim(count + 16, alloc_flags, flags) > 0))
            continue;
        break;
    }
    return 0;
}
void *pmm__malloc_dma32_flags(int count, u32 alloc_flags)
{
    void *ptr = pmm__malloc_dma32_raw_flags(count, alloc_flags);
    if (ptr)
        memset(ptr, 0, (usize)count * PAGE_SIZE);
    return ptr;
}
void *pmm__malloc_dma32(int count)
{
    return pmm__malloc_dma32_flags(count, 0U);
}
void pmm__mfree_page(void *ptr)
{
    if (!ptr)
        return;
    pmm__dec_ref((u64)ptr);
}
void pmm__mfree_pages(void *ptr, int count)
{
    if (!ptr || count <= 0 || !pmm_refcnt__)
        return;
    if (count == 1)
    {
        pmm__dec_ref((u64)ptr);
        return;
    }
    u64 base = (u64)ptr / PAGE_SIZE;
    if (base >= pmm_total_pages__)
        return;
    u64 freed = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&pmm_lock__, &flags);
    for (int i = 0; i < count; i++)
    {
        u64 cur = base + (u64)i;
        if (cur < pmm_prot_pages__ || cur >= pmm_total_pages__)
            continue;
        u32 ref = __atomic_load_n(&pmm_refcnt__[cur], __ATOMIC_ACQUIRE);
        while (ref > 0)
        {
            if (__atomic_compare_exchange_n(&pmm_refcnt__[cur], &ref, ref - 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            {
                if (ref == 1U)
                {
                    rm_pmm_bit__(cur);
                    freed++;
                }
                break;
            }
        }
    }
    if (freed == (u64)count && base >= pmm_prot_pages__ && base < __atomic_load_n(&pmm_alloc_limit__, __ATOMIC_RELAXED))
        pmm_contig_last__ = base;
    spin_unlock_irqrestore(&pmm_lock__, flags);
    if (freed > 0)
        __atomic_sub_fetch(&pmm_used_pages__, freed, __ATOMIC_RELAXED);
}
void pmm__inc_ref(u64 paddr)
{
    if (!pmm_refcnt__)
        return;
    u64 page = paddr / PAGE_SIZE;
    if (page < pmm_prot_pages__ || page >= pmm_total_pages__)
        return;
    u32 cur = __atomic_load_n(&pmm_refcnt__[page], __ATOMIC_RELAXED);
    while (cur > 0 && cur < 0xFFFFFFFFU)
    {
        if (__atomic_compare_exchange_n(&pmm_refcnt__[page], &cur, cur + 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            return;
    }
}
u32 pmm__dec_ref(u64 paddr)
{
    if (!pmm_refcnt__)
        return 0;
    u64 page = paddr / PAGE_SIZE;
    if (page < pmm_prot_pages__ || page >= pmm_total_pages__)
        return 0;
    u32 cur = __atomic_load_n(&pmm_refcnt__[page], __ATOMIC_ACQUIRE);
    while (cur > 0)
    {
        if (__atomic_compare_exchange_n(&pmm_refcnt__[page], &cur, cur - 1U, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            u32 ret = cur - 1U;
            if (ret == 0)
            {
                __atomic_sub_fetch(&pmm_used_pages__, 1ULL, __ATOMIC_RELAXED);
                pmm__push_free_page(page);
            }
            return ret;
        }
    }
    return 0;
}
u32 pmm__fetch_ref(u64 paddr)
{
    if (!pmm_refcnt__)
        return 0;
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
u64 pmm__fetch_free_pages(void)
{
    u64 lim = __atomic_load_n(&pmm_alloc_limit__, __ATOMIC_ACQUIRE);
    u64 used = __atomic_load_n(&pmm_used_pages__, __ATOMIC_RELAXED);
    return (lim > used) ? (lim - used) : 0;
}
u64 pmm__fetch_low_watermark(void)
{
    return __atomic_load_n(&pmm_low_watermark__, __ATOMIC_RELAXED);
}
u64 pmm__fetch_reclaimed_pages(void)
{
    return __atomic_load_n(&pmm_reclaimed_pages__, __ATOMIC_RELAXED);
}
int pmm__reclaim_now(int pages)
{
    if (pages <= 0)
        pages = 32;
    int freed = pmm__drain_local_mag();
    if (__atomic_exchange_n(&pmm_in_reclaim__, 1, __ATOMIC_ACQ_REL) == 0)
    {
        freed += pmm__reclaim_caches(pages, true);
        __atomic_store_n(&pmm_in_reclaim__, 0, __ATOMIC_RELEASE);
    }
    return freed;
}

// end