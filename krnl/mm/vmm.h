// vmm.h
// last updated: 26/12/2026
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
bool vmm__move_pages(u64 *pml4, u64 old_addr, u64 new_addr, u64 num_pages);
u64 vmm__count_user_pages(u64 *pml4);
void vmm__set_pml4(u64 *pml4);
u64 *mk_pml4(void);
u64 *mk_pml4_cow(u64 *parent_pml4);
u64 *mk_pml4_cow_no_flush(u64 *parent_pml4);
u64 *vmm__fetch_pte(u64 *pml4, u64 vaddr);
bool vmm__read_user_i32_atomic(u64 *pml4, u64 uaddr, i32 *out_val);
bool vmm__fetch_user_shared_phys(u64 *pml4, u64 uaddr, u64 *out_phys);
u64 vmm__pin_shared_dirty_page(u64 *pml4, u64 vaddr, bool is_force);
bool vmm__handle_cow(u64 *pml4, u64 fault_addr);
bool vmm__alloc_demand_page(u64 *pml4, u64 fault_addr);
bool vmm__try_alloc_demand_page(u64 *pml4, u64 fault_addr, u64 page_flags);
bool vmm__try_map_fault_page(u64 *pml4, u64 fault_addr, u64 phys_addr, u64 page_flags);
u64 *vmm__fetch_pml4(void);
void rm_pml4(u64 *pml4);
bool is_user_mem_ok(u64 *pml4, u64 vaddr, u64 len, bool is_write);
int vmm__mprotect_pages(u64 *pml4, u64 addr, u64 num_pages, bool allow_write, bool allow_exec);
int vmm__mprotect_pages_ex(u64 *pml4, u64 addr, u64 num_pages, bool allow_user, bool allow_write, bool allow_exec);
int vmm__mprotect_pages_opt(u64 *pml4, u64 addr, u64 num_pages, bool can_user, bool can_write, bool can_exec, bool can_unmapped);
void *vmm__map_mmio(u64 phys_addr, u64 size);
void *vmm__map_wc(u64 phys_addr, u64 size);
bool is_vmm_vmalloc_ready(void);
void *vmm__vmalloc(u64 num_pages);
void vmm__vfree(void *ptr, u64 num_pages);
struct task_vm;
int mmap__flush_vm_range(struct task_vm *vm, u64 *pml4, u64 addr, u64 len, bool clear_regions);
int mmap__clone_shared_regions(struct task_vm *dst_vm, struct task_vm *src_vm);
void mmap__release_shared_regions(struct task_vm *vm);
int mmap__alloc_va_locked(struct task_vm *vm, u64 aligned_len, u32 prot, u32 flags, u64 *out_va);
void mmap__remove_vma_locked(struct task_vm *vm, u64 start, u64 len);
bool mmap__try_fault_vma(struct task_vm *vm, u64 *pml4, u64 fault_addr, bool is_write, bool is_exec);
int mmap__clone_vmas_locked(struct task_vm *dst_vm, struct task_vm *src_vm);
void mmap__release_vmas(struct task_vm *vm);

// end