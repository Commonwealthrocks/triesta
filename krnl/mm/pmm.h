// pmm.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#define PAGE_SIZE 4096
void pmm__init(void);
void *pmm__malloc_page(void);
void *pmm__malloc_pages(int count);
void pmm__mfree_page(void *ptr);
void pmm__mfree_pages(void *ptr, int count);
void pmm__inc_ref(u64 paddr);
u16 pmm__dec_ref(u64 paddr);
u16 pmm__fetch_ref(u64 paddr);
u64 pmm__fetch_total_mem(void);
u64 pmm__fetch_total_pages(void);
u64 pmm__fetch_used_pages(void);

// end