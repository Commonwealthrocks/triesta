// pmm.h
// last updated: 26/12/2026
#pragma once
#include "types.h"
#define PAGE_SIZE 4096
#define PMM_NO_RECLAIM 1U
void pmm__init(void);
void pmm__set_high_mem_ready(u64 mapped_bytes);
void pmm__enable_magazines(void);
void *pmm__malloc_page(void);
void *pmm__malloc_page_flags(u32 alloc_flags);
void *pmm__malloc_pages(int count);
void *pmm__malloc_pages_flags(int count, u32 alloc_flags);
void *pmm__malloc_page_raw(void);
void *pmm__malloc_page_raw_flags(u32 alloc_flags);
void *pmm__malloc_pages_raw(int count);
void *pmm__malloc_pages_raw_flags(int count, u32 alloc_flags);
void *pmm__malloc_dma32(int count);
void *pmm__malloc_dma32_flags(int count, u32 alloc_flags);
void *pmm__malloc_dma32_raw_flags(int count, u32 alloc_flags);
void pmm__mfree_page(void *ptr);
void pmm__mfree_pages(void *ptr, int count);
void pmm__inc_ref(u64 paddr);
u32 pmm__dec_ref(u64 paddr);
u32 pmm__fetch_ref(u64 paddr);
u64 pmm__fetch_total_mem(void);
u64 pmm__fetch_total_pages(void);
u64 pmm__fetch_used_pages(void);
u64 pmm__fetch_free_pages(void);
u64 pmm__fetch_low_watermark(void);
u64 pmm__fetch_reclaimed_pages(void);
int pmm__reclaim_now(int pages);

// end