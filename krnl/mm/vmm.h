// vmm.h
// last updated: 07/12/2026
#pragma once
#include "types.h"
#define PAGE_PRESENT (1ULL << 0)
#define PAGE_WRITE (1ULL << 1)
#define PAGE_USER (1ULL << 2)
#define PAGE_PWT (1ULL << 3)
#define PAGE_PCD (1ULL << 4)
#define PAGE_COW (1ULL << 9)
#define PAGE_MMIO (1ULL << 10)
#define PAGE_SHARED (1ULL << 11)
#define PAGE_PROT_NONE (1ULL << 52)
#define PAGE_NX (1ULL << 63)
#define PTE_ADDR_MASK 0x000FFFFFFFFFF000ULL
#ifndef PAGE_SIZE
#define PAGE_SIZE 4096
#endif
extern u64 *kern_pml4__;
void vmm__init(void);
bool vmm__map_page(u64 *pml4, u64 vaddr, u64 paddr, u64 flags);
bool vmm__unmap_page(u64 *pml4, u64 vaddr);
void vmm__unmap_range(u64 *pml4, u64 addr, u64 num_pages);
void vmm__set_pml4(u64 *pml4);
u64 *mk_pml4(void);
u64 *mk_pml4_cow(u64 *parent_pml4);
u64 *vmm__fetch_pte(u64 *pml4, u64 vaddr);
bool vmm__handle_cow(u64 *pml4, u64 fault_addr);
bool vmm__alloc_demand_page(u64 *pml4, u64 fault_addr);
u64 *vmm__fetch_pml4(void);
void rm_pml4(u64 *pml4);
bool is_user_mem_ok(u64 *pml4, u64 vaddr, u64 len, bool is_write);
int vmm__mprotect_pages(u64 *pml4, u64 addr, u64 num_pages, bool allow_write, bool allow_exec);
int vmm__mprotect_pages_ex(u64 *pml4, u64 addr, u64 num_pages, bool allow_user, bool allow_write, bool allow_exec);
void *vmm__map_mmio(u64 phys_addr, u64 size);
void *vmm__map_wc(u64 phys_addr, u64 size);
struct task_vm;
void mmap__flush_vm_range(struct task_vm *vm, u64 *pml4, u64 addr, u64 len, bool clear_regions);
void mmap__clone_shared_regions(struct task_vm *dst_vm, struct task_vm *src_vm);
void mmap__release_shared_regions(struct task_vm *vm);

// end