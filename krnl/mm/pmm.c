// pmm.c
// last updated: 17/11/2026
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
        if (map[i].type_ != E820_USABLE)
            continue;
        u64 end = map[i].base_addr_ + map[i].len_;
        if (end > ceiling)
            end = ceiling;
        if (end > max_addr)
            max_addr = end;
        if (map[i].base_addr_ < ceiling)
        {
            u64 avail = (end > map[i].base_addr_) ? (end - map[i].base_addr_) : 0;
            pmm_usable_mem__ += avail;
        }
    }
    pmm_total_pages__ = max_addr / PAGE_SIZE;
    u64 bitmap_size = (pmm_total_pages__ + 7) / 8;
    u64 refcnt_bytes = pmm_total_pages__ * sizeof(u32);
    extern char kernel_end[];
    u64 kernel_end_addr = (u64)kernel_end;
    u64 bitmap_addr = (kernel_end_addr + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
    if (bitmap_addr < 0x200000ULL)
        bitmap_addr = 0x200000ULL;
    pmm_bitmap__ = (u8 *)bitmap_addr;
    u64 refcnt_addr = (bitmap_addr + bitmap_size + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
    pmm_refcnt__ = (u32 *)refcnt_addr;
    u64 meta_end = (refcnt_addr + refcnt_bytes + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
    for (u64 i = 0; i < bitmap_size; i++)
        pmm_bitmap__[i] = 0xFF;
    for (u64 i = 0; i < pmm_total_pages__; i++)
        pmm_refcnt__[i] = 0;
    for (u32 i = 0; i < count; i++)
    {
        if (map[i].type_ != E820_USABLE || map[i].base_addr_ >= ceiling)
            continue;
        u64 start_page = map[i].base_addr_ / PAGE_SIZE;
        u64 region_end = map[i].base_addr_ + map[i].len_;
        if (region_end > ceiling)
            region_end = ceiling;
        u64 end_page = region_end / PAGE_SIZE;
        for (u64 p = start_page; p < end_page; p++)
            rm_pmm_bit__(p);
    }
    u64 prot_end = meta_end > 0x800000ULL ? meta_end : 0x800000ULL;
    pmm_prot_pages__ = (prot_end / PAGE_SIZE) + 1;
    if (pmm_prot_pages__ > pmm_total_pages__)
        pmm_prot_pages__ = pmm_total_pages__;
    for (u64 p = 0; p < pmm_prot_pages__; p++)
        set_pmm_bit__(p);
}
void *pmm__malloc_page(void)
{
    return pmm__malloc_pages(1);
}
void *pmm__malloc_pages(int count)
{
    if (count <= 0 || pmm_total_pages__ == 0 || !pmm_refcnt__)
        return 0;
    for (int attempt = 0; attempt < 2; attempt++)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&pmm_lock__, &flags);
        int consecutive = 0;
        u64 start_page = 0;
        u64 start_search = pmm_last_page__;
        u64 i = start_search;
        do
        {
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
                    pmm_last_page__ = start_page + (u64)count;
                    if (pmm_last_page__ >= pmm_total_pages__)
                        pmm_last_page__ = 0;
                    spin_unlock_irqrestore(&pmm_lock__, flags);
                    for (int z = 0; z < count; z++)
                        memset((void *)((start_page + (u64)z) * PAGE_SIZE), 0, PAGE_SIZE);
                    return (void *)(start_page * PAGE_SIZE);
                }
            }
            else
            {
                consecutive = 0;
            }
            i++;
            if (i >= pmm_total_pages__)
            {
                i = 0;
                consecutive = 0;
            }
        } while (i != start_search);
        spin_unlock_irqrestore(&pmm_lock__, flags);
        if (attempt == 0 && bcache__shrink(count + 16) > 0)
            continue;
        break;
    }
    return 0;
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
                memset((void *)(cur * PAGE_SIZE), 0, PAGE_SIZE);
                rm_pmm_bit__(cur);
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
            memset((void *)(page * PAGE_SIZE), 0, PAGE_SIZE);
            rm_pmm_bit__(page);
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
    u64 used = 0;
    for (u64 i = 0; i < pmm_total_pages__; i++)
    {
        if (is_pmm_bit_set(i))
            used++;
    }
    return used;
}

// end