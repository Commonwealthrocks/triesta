// vmm.c
// last updated: 26/12/2026
#include "vmm.h"
#include "heap.h"
#include "page_cache.h"
#include "pmm.h"
#include "arch/smp.h"
#include "core/serial.h"
#include "core/task.h"
#include "drivers/terminal.h"
#include "dlib/string.h"
u64 *kern_pml4__ = 0;
int kern_pdpt_cnt__ = 4;
#define VMALLOC_BASE 0x10000000000ULL
#define VMALLOC_END 0x18000000000ULL
#define VMALLOC_MAX_HOLES 4096
#define VMALLOC_MAX_DEFER 256
struct vmalloc_hole
{
    u64 base_;
    u64 pages_;
};
static smp_spinlock_t cow_lock__ = SMP_SPINLOCK_INIT;
static smp_spinlock_t mmio_lock__ = SMP_SPINLOCK_INIT;
static smp_spinlock_t vmalloc_lock__ = SMP_SPINLOCK_INIT;
static u64 mmio_next_va__ = 0x8000000000ULL;
static u64 vmalloc_next_va__ = VMALLOC_BASE;
static struct vmalloc_hole vmalloc_holes__[VMALLOC_MAX_HOLES];
static int vmalloc_hole_cnt__ = 0;
static struct vmalloc_hole vmalloc_defer__[VMALLOC_MAX_DEFER];
static int vmalloc_defer_cnt__ = 0;
u64 *vmm__fetch_pml4(void)
{
    u64 cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    return (u64 *)(cr3 & ~0xFFFULL);
}
void vmm__set_pml4(u64 *pml4)
{
    __asm__ __volatile__("mov %0, %%cr3" : : "r"((u64)pml4));
}
u64 *mk_pml4(void)
{
    u64 *new_pml4 = (u64 *)pmm__malloc_page();
    if (!new_pml4)
        return 0;
    u64 *base_pml4 = kern_pml4__ ? kern_pml4__ : vmm__fetch_pml4();
    if (base_pml4 && (base_pml4[0] & PAGE_PRESENT))
    {
        u64 *old_pdpt = (u64 *)(base_pml4[0] & ~0xFFFULL);
        u64 *new_pdpt = (u64 *)pmm__malloc_page();
        if (!new_pdpt)
        {
            pmm__mfree_page(new_pml4);
            return 0;
        }
        for (int i = 0; i < kern_pdpt_cnt__; i++)
            new_pdpt[i] = old_pdpt[i];
        new_pml4[0] = ((u64)new_pdpt & ~0xFFFULL) | (base_pml4[0] & 0xFFFULL) | PAGE_PRESENT | PAGE_WRITE | PAGE_USER;
    }
    if (base_pml4 && (base_pml4[1] & PAGE_PRESENT))
        new_pml4[1] = base_pml4[1];
    if (base_pml4 && (base_pml4[2] & PAGE_PRESENT))
        new_pml4[2] = base_pml4[2];
    return new_pml4;
}
static u64 *vmm__fetch_pte_any(u64 *pml4, u64 vaddr)
{
    if (!pml4)
        return 0;
    u64 pml4_idx = (vaddr >> 39) & 0x1FF;
    u64 pdpt_idx = (vaddr >> 30) & 0x1FF;
    u64 pd_idx = (vaddr >> 21) & 0x1FF;
    u64 pt_idx = (vaddr >> 12) & 0x1FF;
    if (!(pml4[pml4_idx] & PAGE_PRESENT))
        return 0;
    u64 *pdpt = (u64 *)(pml4[pml4_idx] & PTE_ADDR_MASK);
    if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
        return 0;
    u64 *pd = (u64 *)(pdpt[pdpt_idx] & PTE_ADDR_MASK);
    if (!(pd[pd_idx] & PAGE_PRESENT))
        return 0;
    if (pd[pd_idx] & (1ULL << 7))
        return 0;
    u64 *pt = (u64 *)(pd[pd_idx] & PTE_ADDR_MASK);
    if (!(pt[pt_idx] & (PAGE_PRESENT | PAGE_PROT_NONE)))
        return 0;
    return &pt[pt_idx];
}
u64 *vmm__fetch_pte(u64 *pml4, u64 vaddr)
{
    u64 *pte = vmm__fetch_pte_any(pml4, vaddr);
    if (!pte || !(*pte & PAGE_PRESENT))
        return 0;
    return pte;
}
bool vmm__fetch_user_shared_phys(u64 *pml4, u64 uaddr, u64 *out_phys)
{
    if (!pml4 || !out_phys)
        return false;
    irq_flags_t cflags;
    spin_lock_irqsave(&cow_lock__, &cflags);
    u64 *pte = vmm__fetch_pte(pml4, uaddr & ~0xFFFULL);
    bool is_shared = false;
    if (pte && (*pte & PAGE_PRESENT) && (*pte & PAGE_USER) && !(*pte & PAGE_MMIO) && (*pte & PAGE_SHARED))
    {
        *out_phys = (*pte & PTE_ADDR_MASK);
        is_shared = true;
    }
    spin_unlock_irqrestore(&cow_lock__, cflags);
    return is_shared;
}
bool vmm__read_user_i32_atomic(u64 *pml4, u64 uaddr, i32 *out_val)
{
    if (!pml4 || !out_val || (uaddr & 3ULL) != 0)
        return false;
    u64 max_direct = (u64)kern_pdpt_cnt__ << 30;
    irq_flags_t cflags;
    spin_lock_irqsave(&cow_lock__, &cflags);
    u64 *pte = vmm__fetch_pte(pml4, uaddr & ~0xFFFULL);
    if (!pte || !(*pte & PAGE_PRESENT) || !(*pte & PAGE_USER) || (*pte & PAGE_MMIO))
    {
        spin_unlock_irqrestore(&cow_lock__, cflags);
        return false;
    }
    u64 paddr = (*pte & PTE_ADDR_MASK);
    if (paddr >= max_direct)
    {
        spin_unlock_irqrestore(&cow_lock__, cflags);
        return false;
    }
    *out_val = *(const volatile i32 *)(paddr | (uaddr & 0xFFFULL));
    spin_unlock_irqrestore(&cow_lock__, cflags);
    return true;
}
u64 *mk_pml4_cow_no_flush(u64 *parent_pml4)
{
    if (!parent_pml4)
        return 0;
    u64 *new_pml4 = (u64 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
    if (!new_pml4)
        return 0;
    for (int i = 0; i < 512; i++)
    {
        if (!(parent_pml4[i] & PAGE_PRESENT))
            continue;
        if (i == 1 || i == 2)
        {
            new_pml4[i] = parent_pml4[i];
            continue;
        }
        u64 *old_pdpt = (u64 *)(parent_pml4[i] & PTE_ADDR_MASK);
        u64 *new_pdpt = (u64 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
        if (!new_pdpt)
        {
            rm_pml4(new_pml4);
            return 0;
        }
        new_pml4[i] = ((u64)new_pdpt & PTE_ADDR_MASK) | (parent_pml4[i] & ~PTE_ADDR_MASK);
        int start_j = 0;
        if (i == 0)
        {
            for (int j = 0; j < kern_pdpt_cnt__; j++)
                new_pdpt[j] = old_pdpt[j];
            start_j = kern_pdpt_cnt__;
        }
        for (int j = start_j; j < 512; j++)
        {
            if (!(old_pdpt[j] & PAGE_PRESENT))
                continue;
            u64 *old_pd = (u64 *)(old_pdpt[j] & PTE_ADDR_MASK);
            u64 *new_pd = (u64 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
            if (!new_pd)
            {
                rm_pml4(new_pml4);
                return 0;
            }
            new_pdpt[j] = ((u64)new_pd & PTE_ADDR_MASK) | (old_pdpt[j] & ~PTE_ADDR_MASK);
            for (int k = 0; k < 512; k++)
            {
                if (!(old_pd[k] & PAGE_PRESENT))
                    continue;
                if (old_pd[k] & (1ULL << 7))
                {
                    new_pd[k] = old_pd[k];
                    continue;
                }
                u64 *old_pt = (u64 *)(old_pd[k] & PTE_ADDR_MASK);
                u64 *new_pt = (u64 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
                if (!new_pt)
                {
                    rm_pml4(new_pml4);
                    return 0;
                }
                new_pd[k] = ((u64)new_pt & PTE_ADDR_MASK) | (old_pd[k] & ~PTE_ADDR_MASK);
                irq_flags_t cow_flags;
                spin_lock_irqsave(&cow_lock__, &cow_flags);
                for (int l = 0; l < 512; l++)
                {
                    if (!(old_pt[l] & (PAGE_PRESENT | PAGE_PROT_NONE)))
                        continue;
                    u64 pte = old_pt[l];
                    u64 paddr = pte & PTE_ADDR_MASK;
                    if (pte & PAGE_MMIO)
                    {
                        new_pt[l] = pte;
                    }
                    else if (pte & PAGE_SHARED)
                    {
                        new_pt[l] = pte;
                        pmm__inc_ref(paddr);
                    }
                    else if (pte & (PAGE_USER | PAGE_PROT_NONE))
                    {
                        if (pte & PAGE_WRITE)
                        {
                            pte &= ~PAGE_WRITE;
                            pte |= PAGE_COW;
                            old_pt[l] = pte;
                        }
                        new_pt[l] = pte;
                        pmm__inc_ref(paddr);
                    }
                    else
                    {
                        new_pt[l] = pte;
                    }
                }
                spin_unlock_irqrestore(&cow_lock__, cow_flags);
            }
        }
    }
    u64 cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    if ((cr3 & PTE_ADDR_MASK) == ((u64)parent_pml4 & PTE_ADDR_MASK))
        __asm__ __volatile__("mov %0, %%cr3" : : "r"(cr3));
    return new_pml4;
}
u64 *mk_pml4_cow(u64 *parent_pml4)
{
    u64 *new_pml4 = mk_pml4_cow_no_flush(parent_pml4);
    if (new_pml4)
        smp__tlb_shootdown((u64)parent_pml4, 0);
    return new_pml4;
}
bool vmm__handle_cow(u64 *pml4, u64 fault_addr)
{
    if (!pml4)
        return false;
    u64 page_addr = fault_addr & ~0xFFFULL;
    irq_flags_t flags;
    spin_lock_irqsave(&cow_lock__, &flags);
    u64 *pte_ptr = vmm__fetch_pte(pml4, page_addr);
    if (!pte_ptr)
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return false;
    }
    u64 pte = *pte_ptr;
    if (!(pte & PAGE_PRESENT) || !(pte & PAGE_COW))
    {
        bool ok = (pte & PAGE_PRESENT) && (pte & PAGE_USER) && (pte & PAGE_WRITE);
        spin_unlock_irqrestore(&cow_lock__, flags);
        return ok;
    }
    u64 old_paddr = pte & PTE_ADDR_MASK;
    u64 deferred_free = 0;
    if (pmm__fetch_ref(old_paddr) > 1)
    {
        void *new_page = pmm__malloc_page_raw_flags(PMM_NO_RECLAIM);
        if (!new_page)
        {
            spin_unlock_irqrestore(&cow_lock__, flags);
            return false;
        }
        memcpy(new_page, (void *)old_paddr, PAGE_SIZE);
        deferred_free = old_paddr;
        u64 new_pte = ((u64)new_page & PTE_ADDR_MASK) | (pte & ~PTE_ADDR_MASK);
        new_pte &= ~PAGE_COW;
        new_pte |= PAGE_WRITE;
        *pte_ptr = new_pte;
    }
    else
    {
        pte &= ~PAGE_COW;
        pte |= PAGE_WRITE;
        *pte_ptr = pte;
    }
    spin_unlock_irqrestore(&cow_lock__, flags);
    smp__tlb_shootdown((u64)pml4, page_addr);
    if (deferred_free)
        pmm__dec_ref(deferred_free);
    return true;
}
u64 vmm__pin_shared_dirty_page(u64 *pml4, u64 vaddr, bool is_force)
{
    if (!pml4)
        return 0;
    u64 page_addr = vaddr & ~0xFFFULL;
    irq_flags_t flags;
    spin_lock_irqsave(&cow_lock__, &flags);
    u64 *pte = vmm__fetch_pte(pml4, page_addr);
    if (!pte || !(*pte & PAGE_PRESENT) || !(*pte & PAGE_WRITE) || (*pte & PAGE_MMIO))
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return 0;
    }
    if (!is_force && !(*pte & (1ULL << 6)))
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return 0;
    }
    u64 paddr = (*pte) & PTE_ADDR_MASK;
    if (!paddr)
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return 0;
    }
    pmm__inc_ref(paddr);
    *pte &= ~(1ULL << 6);
    spin_unlock_irqrestore(&cow_lock__, flags);
    smp__tlb_shootdown((u64)pml4, page_addr);
    return paddr;
}
static bool vmm__map_page_locked(u64 *pml4, u64 vaddr, u64 paddr, u64 flags, u64 *out_replaced_paddr, bool *out_was_present)
{
    if (out_replaced_paddr)
        *out_replaced_paddr = 0;
    if (out_was_present)
        *out_was_present = false;
    u64 pml4_idx = (vaddr >> 39) & 0x1FF;
    u64 pdpt_idx = (vaddr >> 30) & 0x1FF;
    u64 pd_idx = (vaddr >> 21) & 0x1FF;
    u64 pt_idx = (vaddr >> 12) & 0x1FF;
    bool is_user_tree = ((flags & (PAGE_USER | PAGE_PROT_NONE)) != 0);
    u64 inter_flags = PAGE_PRESENT | PAGE_WRITE | (is_user_tree ? PAGE_USER : 0ULL);
    if (!(pml4[pml4_idx] & PAGE_PRESENT))
    {
        u64 *pdpt = (u64 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
        if (!pdpt)
            return false;
        pml4[pml4_idx] = ((u64)pdpt & ~0xFFFULL) | inter_flags;
    }
    else
    {
        if (is_user_tree)
            pml4[pml4_idx] |= PAGE_USER;
        if (flags & PAGE_WRITE)
            pml4[pml4_idx] |= PAGE_WRITE;
    }
    u64 *pdpt = (u64 *)(pml4[pml4_idx] & PTE_ADDR_MASK);
    if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
    {
        u64 *pd = (u64 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
        if (!pd)
            return false;
        pdpt[pdpt_idx] = ((u64)pd & PTE_ADDR_MASK) | inter_flags;
    }
    else
    {
        if (is_user_tree)
            pdpt[pdpt_idx] |= PAGE_USER;
        if (flags & PAGE_WRITE)
            pdpt[pdpt_idx] |= PAGE_WRITE;
    }
    u64 *pd = (u64 *)(pdpt[pdpt_idx] & PTE_ADDR_MASK);
    if (pd[pd_idx] & (1ULL << 7))
        return false;
    if (!(pd[pd_idx] & PAGE_PRESENT))
    {
        u64 *pt = (u64 *)pmm__malloc_page_flags(PMM_NO_RECLAIM);
        if (!pt)
            return false;
        pd[pd_idx] = ((u64)pt & PTE_ADDR_MASK) | inter_flags;
    }
    else
    {
        if (is_user_tree)
            pd[pd_idx] |= PAGE_USER;
        if (flags & PAGE_WRITE)
            pd[pd_idx] |= PAGE_WRITE;
    }
    u64 *pt = (u64 *)(pd[pd_idx] & PTE_ADDR_MASK);
    u64 old_pte = pt[pt_idx];
    if (old_pte & PAGE_PRESENT)
    {
        if (out_was_present)
            *out_was_present = true;
    }
    if ((old_pte & (PAGE_PRESENT | PAGE_PROT_NONE)) && !(old_pte & PAGE_MMIO))
    {
        u64 old_pa = old_pte & PTE_ADDR_MASK;
        if (old_pa && old_pa != (paddr & PTE_ADDR_MASK) && out_replaced_paddr)
            *out_replaced_paddr = old_pa;
    }
    if (flags & PAGE_PROT_NONE)
        pt[pt_idx] = (paddr & PTE_ADDR_MASK) | (flags & ~(PAGE_PRESENT | PAGE_USER));
    else
        pt[pt_idx] = (paddr & PTE_ADDR_MASK) | flags | PAGE_PRESENT;
    u64 cur_cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cur_cr3));
    if (pml4 == kern_pml4__ || (cur_cr3 & PTE_ADDR_MASK) == ((u64)pml4 & PTE_ADDR_MASK))
        __asm__ __volatile__("invlpg (%0)" : : "r"(vaddr) : "memory");
    return true;
}
bool vmm__try_map_fault_page(u64 *pml4, u64 fault_addr, u64 phys_addr, u64 page_flags)
{
    if (!pml4 || !phys_addr)
    {
        if (phys_addr)
            pmm__mfree_page((void *)phys_addr);
        return false;
    }
    u64 page = fault_addr & ~0xFFFULL;
    irq_flags_t flags;
    spin_lock_irqsave(&cow_lock__, &flags);
    u64 *cur_pte = vmm__fetch_pte_any(pml4, page);
    if (cur_pte && (*cur_pte & (PAGE_PRESENT | PAGE_PROT_NONE)))
    {
        bool is_ok = ((*cur_pte & PAGE_PRESENT) != 0) && ((*cur_pte & PAGE_USER) != 0);
        if (is_ok && (page_flags & PAGE_WRITE) && !(*cur_pte & PAGE_WRITE) && !(*cur_pte & PAGE_COW))
            is_ok = false;
        if (is_ok && !(page_flags & PAGE_NX) && (*cur_pte & PAGE_NX))
            is_ok = false;
        spin_unlock_irqrestore(&cow_lock__, flags);
        pmm__mfree_page((void *)phys_addr);
        return is_ok;
    }
    if (!vmm__map_page_locked(pml4, page, phys_addr, page_flags, 0, 0))
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        pmm__mfree_page((void *)phys_addr);
        return false;
    }
    spin_unlock_irqrestore(&cow_lock__, flags);
    return true;
}
bool vmm__try_alloc_demand_page(u64 *pml4, u64 fault_addr, u64 page_flags)
{
    if (!pml4)
        return false;
    u64 page = fault_addr & ~0xFFFULL;
    irq_flags_t flags;
    spin_lock_irqsave(&cow_lock__, &flags);
    u64 *cur_pte = vmm__fetch_pte_any(pml4, page);
    if (cur_pte && (*cur_pte & (PAGE_PRESENT | PAGE_PROT_NONE)))
    {
        bool is_ok = ((*cur_pte & PAGE_PRESENT) != 0) && ((*cur_pte & PAGE_USER) != 0);
        if (is_ok && (page_flags & PAGE_WRITE) && !(*cur_pte & PAGE_WRITE) && !(*cur_pte & PAGE_COW))
            is_ok = false;
        if (is_ok && !(page_flags & PAGE_NX) && (*cur_pte & PAGE_NX))
            is_ok = false;
        spin_unlock_irqrestore(&cow_lock__, flags);
        return is_ok;
    }
    void *phys = pmm__malloc_page_flags(PMM_NO_RECLAIM);
    if (!phys)
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return false;
    }
    if (!vmm__map_page_locked(pml4, page, (u64)phys, page_flags, 0, 0))
    {
        pmm__mfree_page(phys);
        spin_unlock_irqrestore(&cow_lock__, flags);
        return false;
    }
    spin_unlock_irqrestore(&cow_lock__, flags);
    return true;
}
bool vmm__alloc_demand_page(u64 *pml4, u64 fault_addr)
{
    return vmm__try_alloc_demand_page(pml4, fault_addr, PAGE_PRESENT | PAGE_WRITE | PAGE_USER | PAGE_NX);
}
bool vmm__map_page(u64 *pml4, u64 vaddr, u64 paddr, u64 flags)
{
    if (!pml4)
        return false;
    u64 replaced_paddr = 0;
    bool was_present = false;
    irq_flags_t cflags;
    spin_lock_irqsave(&cow_lock__, &cflags);
    bool ok = vmm__map_page_locked(pml4, vaddr, paddr, flags, &replaced_paddr, &was_present);
    spin_unlock_irqrestore(&cow_lock__, cflags);
    if (ok && was_present)
        smp__tlb_shootdown((u64)pml4, vaddr);
    if (ok && replaced_paddr)
        pmm__mfree_page((void *)replaced_paddr);
    return ok;
}
bool vmm__unmap_page(u64 *pml4, u64 vaddr)
{
    irq_flags_t flags;
    spin_lock_irqsave(&cow_lock__, &flags);
    u64 pml4_idx = (vaddr >> 39) & 0x1FF;
    u64 pdpt_idx = (vaddr >> 30) & 0x1FF;
    u64 pd_idx = (vaddr >> 21) & 0x1FF;
    u64 pt_idx = (vaddr >> 12) & 0x1FF;
    if (!(pml4[pml4_idx] & PAGE_PRESENT))
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return false;
    }
    u64 *pdpt = (u64 *)(pml4[pml4_idx] & PTE_ADDR_MASK);
    if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return false;
    }
    u64 *pd = (u64 *)(pdpt[pdpt_idx] & PTE_ADDR_MASK);
    if ((pd[pd_idx] & (1ULL << 7)) || !(pd[pd_idx] & PAGE_PRESENT))
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return false;
    }
    u64 *pt = (u64 *)(pd[pd_idx] & PTE_ADDR_MASK);
    if (!(pt[pt_idx] & (PAGE_PRESENT | PAGE_PROT_NONE)))
    {
        spin_unlock_irqrestore(&cow_lock__, flags);
        return false;
    }
    u64 old_pte = pt[pt_idx];
    u64 paddr = old_pte & PTE_ADDR_MASK;
    pt[pt_idx] = 0;
    spin_unlock_irqrestore(&cow_lock__, flags);
    if (old_pte & PAGE_PRESENT)
        smp__tlb_shootdown((u64)pml4, vaddr);
    if (paddr && !(old_pte & PAGE_MMIO))
        pmm__mfree_page((void *)paddr);
    return true;
}
void vmm__unmap_range(u64 *pml4, u64 addr, u64 num_pages)
{
    if (!pml4 || num_pages == 0)
        return;
    if (num_pages == 1)
    {
        vmm__unmap_page(pml4, addr);
        return;
    }
    u64 stack_free[256];
    u64 *free_buf = stack_free;
    u64 free_cap = 256ULL;
    bool is_heap_buf = false;
    if (num_pages > 256ULL && num_pages <= 65536ULL)
    {
        u64 *dyn = (u64 *)malloc_kern(num_pages * sizeof(u64));
        if (dyn)
        {
            free_buf = dyn;
            free_cap = num_pages;
            is_heap_buf = true;
        }
    }
    u64 done = 0;
    while (done < num_pages)
    {
        u64 free_cnt = 0;
        bool was_present = false;
        u64 batch = num_pages - done;
        if (batch > free_cap)
            batch = free_cap;
        irq_flags_t flags;
        spin_lock_irqsave(&cow_lock__, &flags);
        for (u64 i = 0; i < batch; i++)
        {
            u64 vaddr = addr + (done + i) * PAGE_SIZE;
            u64 *pte = vmm__fetch_pte_any(pml4, vaddr);
            if (!pte || !(*pte & (PAGE_PRESENT | PAGE_PROT_NONE)))
                continue;
            u64 old_pte = *pte;
            u64 paddr = old_pte & PTE_ADDR_MASK;
            *pte = 0;
            if (old_pte & PAGE_PRESENT)
                was_present = true;
            if (paddr && !(old_pte & PAGE_MMIO))
                free_buf[free_cnt++] = paddr;
        }
        spin_unlock_irqrestore(&cow_lock__, flags);
        if (was_present)
            smp__tlb_shootdown_range((u64)pml4, addr + done * PAGE_SIZE, batch);
        for (u64 k = 0; k < free_cnt; k++)
            pmm__mfree_page((void *)free_buf[k]);
        done += batch;
    }
    if (is_heap_buf)
        mfree_kern(free_buf);
}
static u64 *vmm__pt_slot_locked(u64 *pml4, u64 vaddr)
{
    u64 pml4_idx = (vaddr >> 39) & 0x1FFULL;
    u64 pdpt_idx = (vaddr >> 30) & 0x1FFULL;
    u64 pd_idx = (vaddr >> 21) & 0x1FFULL;
    u64 pt_idx = (vaddr >> 12) & 0x1FFULL;
    if (!(pml4[pml4_idx] & PAGE_PRESENT))
        return 0;
    u64 *pdpt = (u64 *)(pml4[pml4_idx] & PTE_ADDR_MASK);
    if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
        return 0;
    u64 *pd = (u64 *)(pdpt[pdpt_idx] & PTE_ADDR_MASK);
    if (!(pd[pd_idx] & PAGE_PRESENT) || (pd[pd_idx] & (1ULL << 7)))
        return 0;
    u64 *pt = (u64 *)(pd[pd_idx] & PTE_ADDR_MASK);
    return &pt[pt_idx];
}
static bool vmm__ensure_pt_range(u64 *pml4, u64 base_va, u64 num_pages)
{
    u64 inter_flags = PAGE_PRESENT | PAGE_WRITE | PAGE_USER;
    u64 end_va = base_va + num_pages * PAGE_SIZE;
    u64 cur_va = base_va & ~0x1FFFFFULL;
    while (cur_va < end_va)
    {
        u64 pml4_idx = (cur_va >> 39) & 0x1FFULL;
        u64 pdpt_idx = (cur_va >> 30) & 0x1FFULL;
        u64 pd_idx = (cur_va >> 21) & 0x1FFULL;
        for (;;)
        {
            irq_flags_t flags;
            spin_lock_irqsave(&cow_lock__, &flags);
            if (!(pml4[pml4_idx] & PAGE_PRESENT))
            {
                spin_unlock_irqrestore(&cow_lock__, flags);
                u64 *pdpt = (u64 *)pmm__malloc_page();
                if (!pdpt)
                    return false;
                spin_lock_irqsave(&cow_lock__, &flags);
                if (!(pml4[pml4_idx] & PAGE_PRESENT))
                    pml4[pml4_idx] = ((u64)pdpt & PTE_ADDR_MASK) | inter_flags;
                else
                {
                    spin_unlock_irqrestore(&cow_lock__, flags);
                    pmm__mfree_page(pdpt);
                    continue;
                }
            }
            else
            {
                pml4[pml4_idx] |= PAGE_USER | PAGE_WRITE;
            }
            u64 *pdpt = (u64 *)(pml4[pml4_idx] & PTE_ADDR_MASK);
            if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
            {
                spin_unlock_irqrestore(&cow_lock__, flags);
                u64 *pd = (u64 *)pmm__malloc_page();
                if (!pd)
                    return false;
                spin_lock_irqsave(&cow_lock__, &flags);
                if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
                    pdpt[pdpt_idx] = ((u64)pd & PTE_ADDR_MASK) | inter_flags;
                else
                {
                    spin_unlock_irqrestore(&cow_lock__, flags);
                    pmm__mfree_page(pd);
                    continue;
                }
            }
            else
            {
                pdpt[pdpt_idx] |= PAGE_USER | PAGE_WRITE;
            }
            u64 *pd = (u64 *)(pdpt[pdpt_idx] & PTE_ADDR_MASK);
            if (pd[pd_idx] & (1ULL << 7))
            {
                spin_unlock_irqrestore(&cow_lock__, flags);
                return false;
            }
            if (!(pd[pd_idx] & PAGE_PRESENT))
            {
                spin_unlock_irqrestore(&cow_lock__, flags);
                u64 *pt = (u64 *)pmm__malloc_page();
                if (!pt)
                    return false;
                spin_lock_irqsave(&cow_lock__, &flags);
                if (!(pd[pd_idx] & PAGE_PRESENT))
                    pd[pd_idx] = ((u64)pt & PTE_ADDR_MASK) | inter_flags;
                else
                {
                    spin_unlock_irqrestore(&cow_lock__, flags);
                    pmm__mfree_page(pt);
                    continue;
                }
            }
            else
            {
                pd[pd_idx] |= PAGE_USER | PAGE_WRITE;
            }
            spin_unlock_irqrestore(&cow_lock__, flags);
            break;
        }
        cur_va += 0x200000ULL;
    }
    return true;
}
bool vmm__move_pages(u64 *pml4, u64 old_addr, u64 new_addr, u64 num_pages)
{
    if (!pml4 || num_pages == 0)
        return true;
    if (old_addr == new_addr)
        return true;
    if (!vmm__ensure_pt_range(pml4, new_addr, num_pages))
        return false;
    bool has_moved = false;
    irq_flags_t flags;
    spin_lock_irqsave(&cow_lock__, &flags);
    for (u64 step = 0; step < num_pages; step++)
    {
        u64 idx = (new_addr > old_addr) ? (num_pages - 1ULL - step) : step;
        u64 src_va = old_addr + idx * PAGE_SIZE;
        u64 dst_va = new_addr + idx * PAGE_SIZE;
        u64 *src_pte = vmm__fetch_pte_any(pml4, src_va);
        if (!src_pte || !(*src_pte & (PAGE_PRESENT | PAGE_PROT_NONE)))
            continue;
        u64 *dst_pte = vmm__pt_slot_locked(pml4, dst_va);
        if (!dst_pte)
            continue;
        u64 val = *src_pte;
        *src_pte = 0;
        *dst_pte = val;
        has_moved = true;
    }
    spin_unlock_irqrestore(&cow_lock__, flags);
    if (has_moved)
    {
        smp__tlb_shootdown_range((u64)pml4, old_addr, num_pages);
        smp__tlb_shootdown_range((u64)pml4, new_addr, num_pages);
    }
    return true;
}
u64 vmm__count_user_pages(u64 *pml4)
{
    if (!pml4 || pml4 == kern_pml4__)
        return 0;
    u64 count = 0;
    for (int i = 0; i < 256; i++)
    {
        if (i == 1 || i == 2 || !(pml4[i] & PAGE_PRESENT))
            continue;
        u64 *pdpt = (u64 *)(pml4[i] & PTE_ADDR_MASK);
        int start_j = (i == 0) ? kern_pdpt_cnt__ : 0;
        for (int j = start_j; j < 512; j++)
        {
            if (!(pdpt[j] & PAGE_PRESENT) || (pdpt[j] & (1ULL << 7)))
                continue;
            u64 *pd = (u64 *)(pdpt[j] & PTE_ADDR_MASK);
            for (int k = 0; k < 512; k++)
            {
                if (!(pd[k] & PAGE_PRESENT) || (pd[k] & (1ULL << 7)))
                    continue;
                u64 *pt = (u64 *)(pd[k] & PTE_ADDR_MASK);
                for (int l = 0; l < 512; l++)
                {
                    u64 pte = pt[l];
                    if ((pte & PAGE_PRESENT) && (pte & PAGE_USER) && !(pte & PAGE_MMIO))
                        count++;
                }
            }
        }
    }
    return count;
}
int vmm__mprotect_pages_opt(u64 *pml4, u64 addr, u64 num_pages, bool can_user, bool can_write, bool can_exec, bool can_unmapped)
{
    if (!pml4 || num_pages == 0)
        return -22;
    u64 deferred_free[64];
    int df_cnt = 0;
    int err = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&cow_lock__, &flags);
    if (!can_unmapped)
    {
        for (u64 i = 0; i < num_pages; i++)
        {
            u64 page_vaddr = addr + i * PAGE_SIZE;
            u64 *pte = vmm__fetch_pte_any(pml4, page_vaddr);
            if (!pte || !(*pte & (PAGE_PRESENT | PAGE_PROT_NONE)))
            {
                spin_unlock_irqrestore(&cow_lock__, flags);
                return -12;
            }
        }
    }
    bool has_modified = false;
    for (u64 i = 0; i < num_pages; i++)
    {
        u64 page_vaddr = addr + i * PAGE_SIZE;
        u64 *pte = vmm__fetch_pte_any(pml4, page_vaddr);
        if (!pte || !(*pte & (PAGE_PRESENT | PAGE_PROT_NONE)))
        {
            if (can_unmapped)
                continue;
            err = -12;
            break;
        }
        u64 val = *pte;
        u64 paddr = val & PTE_ADDR_MASK;
        if (can_write)
        {
            if ((val & PAGE_COW) || (!(val & PAGE_SHARED) && pmm__fetch_ref(paddr) > 1))
            {
                if (df_cnt >= 64)
                {
                    spin_unlock_irqrestore(&cow_lock__, flags);
                    smp__tlb_shootdown((u64)pml4, 0);
                    for (int k = 0; k < df_cnt; k++)
                        pmm__dec_ref(deferred_free[k]);
                    df_cnt = 0;
                    has_modified = false;
                }
                else
                {
                    spin_unlock_irqrestore(&cow_lock__, flags);
                }
                void *new_page = pmm__malloc_page_raw();
                if (!new_page)
                {
                    if (has_modified || df_cnt > 0)
                    {
                        smp__tlb_shootdown((u64)pml4, 0);
                        for (int k = 0; k < df_cnt; k++)
                            pmm__dec_ref(deferred_free[k]);
                    }
                    return -12;
                }
                spin_lock_irqsave(&cow_lock__, &flags);
                pte = vmm__fetch_pte_any(pml4, page_vaddr);
                if (!pte || !(*pte & (PAGE_PRESENT | PAGE_PROT_NONE)))
                {
                    spin_unlock_irqrestore(&cow_lock__, flags);
                    pmm__mfree_page(new_page);
                    if (can_unmapped)
                    {
                        spin_lock_irqsave(&cow_lock__, &flags);
                        continue;
                    }
                    err = -12;
                    spin_lock_irqsave(&cow_lock__, &flags);
                    break;
                }
                val = *pte;
                paddr = val & PTE_ADDR_MASK;
                if ((val & PAGE_COW) || (!(val & PAGE_SHARED) && pmm__fetch_ref(paddr) > 1))
                {
                    memcpy(new_page, (const void *)paddr, PAGE_SIZE);
                    deferred_free[df_cnt++] = paddr;
                    val = ((u64)new_page & PTE_ADDR_MASK) | (val & ~PTE_ADDR_MASK);
                }
                else
                {
                    pmm__mfree_page(new_page);
                }
            }
            val &= ~PAGE_COW;
            val |= PAGE_WRITE;
        }
        else
        {
            val &= ~(PAGE_WRITE | PAGE_COW);
        }
        if (can_user)
        {
            val |= PAGE_PRESENT | PAGE_USER;
            val &= ~PAGE_PROT_NONE;
        }
        else
        {
            val &= ~(PAGE_PRESENT | PAGE_USER);
            val |= PAGE_PROT_NONE;
        }
        if (can_exec)
            val &= ~PAGE_NX;
        else
            val |= PAGE_NX;
        *pte = val;
        has_modified = true;
        __asm__ __volatile__("invlpg (%0)" : : "r"(page_vaddr) : "memory");
    }
    spin_unlock_irqrestore(&cow_lock__, flags);
    if (has_modified || df_cnt > 0)
        smp__tlb_shootdown_range((u64)pml4, addr, num_pages);
    for (int k = 0; k < df_cnt; k++)
        pmm__dec_ref(deferred_free[k]);
    return err;
}
int vmm__mprotect_pages_ex(u64 *pml4, u64 addr, u64 num_pages, bool can_user, bool can_write, bool can_exec)
{
    return vmm__mprotect_pages_opt(pml4, addr, num_pages, can_user, can_write, can_exec, false);
}
int vmm__mprotect_pages(u64 *pml4, u64 addr, u64 num_pages, bool allow_write, bool allow_exec)
{
    return vmm__mprotect_pages_ex(pml4, addr, num_pages, true, allow_write, allow_exec);
}
void rm_pml4(u64 *pml4)
{
    if (!pml4 || pml4 == kern_pml4__)
        return;
    for (int i = 0; i < 512; i++)
    {
        if (!(pml4[i] & PAGE_PRESENT) || i == 1 || i == 2)
            continue;
        u64 *pdpt = (u64 *)(pml4[i] & PTE_ADDR_MASK);
        for (int j = 0; j < 512; j++)
        {
            if (i == 0 && j < kern_pdpt_cnt__)
                continue;
            if (!(pdpt[j] & PAGE_PRESENT))
                continue;
            u64 *pd = (u64 *)(pdpt[j] & PTE_ADDR_MASK);
            for (int k = 0; k < 512; k++)
            {
                if (!(pd[k] & PAGE_PRESENT) || (pd[k] & (1ULL << 7)))
                    continue;
                u64 *pt = (u64 *)(pd[k] & PTE_ADDR_MASK);
                for (int l = 0; l < 512; l++)
                {
                    u64 pte = pt[l];
                    if ((pte & (PAGE_PRESENT | PAGE_PROT_NONE)) && (pte & (PAGE_USER | PAGE_PROT_NONE)) && !(pte & PAGE_MMIO))
                    {
                        u64 paddr = pte & PTE_ADDR_MASK;
                        if (paddr)
                            pmm__mfree_page((void *)paddr);
                    }
                    pt[l] = 0;
                }
                pmm__mfree_page((void *)pt);
            }
            pmm__mfree_page((void *)pd);
        }
        pmm__mfree_page((void *)pdpt);
    }
    pmm__mfree_page((void *)pml4);
}
void vmm__init(void)
{
    u64 *cur_pml4 = vmm__fetch_pml4();
    kern_pml4__ = cur_pml4;
    u64 *pdpt = (u64 *)(cur_pml4[0] & PTE_ADDR_MASK);
    for (int g = 4; g < 512; g++)
        pdpt[g] = 0;
    for (int i = 1; i < 512; i++)
        cur_pml4[i] = 0;
    kern_pdpt_cnt__ = 4;
    u64 total_phys = pmm__fetch_total_pages() * PAGE_SIZE;
    int needed_gb = (int)((total_phys + 0x3FFFFFFFULL) >> 30);
    if (needed_gb < 4)
        needed_gb = 4;
    if (needed_gb > 16)
        needed_gb = 16;
    for (int g = 4; g < needed_gb; g++)
    {
        if (!(pdpt[g] & PAGE_PRESENT))
        {
            u64 *pd = (u64 *)pmm__malloc_page();
            if (!pd)
                break;
            u64 phys_base = (u64)g << 30;
            for (int k = 0; k < 512; k++)
                pd[k] = (phys_base + ((u64)k << 21)) | 0x83ULL;
            pdpt[g] = ((u64)pd & PTE_ADDR_MASK) | PAGE_PRESENT | PAGE_WRITE;
        }
        kern_pdpt_cnt__ = g + 1;
    }
    if (!(cur_pml4[1] & PAGE_PRESENT))
    {
        u64 *mmio_pdpt = (u64 *)pmm__malloc_page();
        if (mmio_pdpt)
            cur_pml4[1] = ((u64)mmio_pdpt & PTE_ADDR_MASK) | PAGE_PRESENT | PAGE_WRITE | PAGE_NX;
    }
    if (!(cur_pml4[2] & PAGE_PRESENT))
    {
        u64 *vm_pdpt = (u64 *)pmm__malloc_page();
        if (vm_pdpt)
            cur_pml4[2] = ((u64)vm_pdpt & PTE_ADDR_MASK) | PAGE_PRESENT | PAGE_WRITE | PAGE_NX;
    }
    __asm__ __volatile__("mov %0, %%cr3" : : "r"((u64)cur_pml4) : "memory");
    pmm__set_high_mem_ready((u64)kern_pdpt_cnt__ << 30);
    term__print("VMM initialized using bootloader PML4 at 0x");
    u64 addr = (u64)cur_pml4;
    char hex[17];
    hex[16] = 0;
    const char *chars = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--)
    {
        hex[i] = chars[addr & 0xF];
        addr >>= 4;
    }
    term__print(hex);
    term__print("\n");
}
static bool try_demand_user_page(u64 *pml4, u64 page, bool is_write)
{
    if (!cur_task || (u64 *)cur_task->cr3_ != pml4)
        return false;
    u64 cur_heap = task__heap_end(cur_task);
    bool is_stack = (page >= (0x8000000000ULL - 0x800000ULL) && page < 0x8000000000ULL);
    bool is_heap = (cur_heap > 0x800000000ULL && page >= 0x800000000ULL && page < cur_heap);
    if (is_stack || is_heap)
        return vmm__alloc_demand_page(pml4, page);
    if (cur_task->vm_)
        return mmap__try_fault_vma(cur_task->vm_, pml4, page, is_write, false);
    return false;
}
bool is_user_mem_ok(u64 *pml4, u64 vaddr, u64 len, bool is_write)
{
    if (!pml4 || len == 0)
        return false;
    if (vaddr < 0x400000000ULL || (vaddr + len < vaddr) || (vaddr + len > 0x8000000000ULL))
        return false;
    u64 start_page = vaddr & ~0xFFFULL;
    u64 end_page = (vaddr + len - 1) & ~0xFFFULL;
    for (u64 page = start_page; page <= end_page; page += PAGE_SIZE)
    {
        irq_flags_t cflags;
        spin_lock_irqsave(&cow_lock__, &cflags);
        u64 pml4_idx = (page >> 39) & 0x1FF;
        u64 pdpt_idx = (page >> 30) & 0x1FF;
        u64 pd_idx = (page >> 21) & 0x1FF;
        u64 pt_idx = (page >> 12) & 0x1FF;
        if (!(pml4[pml4_idx] & PAGE_PRESENT))
        {
            spin_unlock_irqrestore(&cow_lock__, cflags);
            if (try_demand_user_page(pml4, page, is_write))
                continue;
            return false;
        }
        if (!(pml4[pml4_idx] & PAGE_USER))
        {
            spin_unlock_irqrestore(&cow_lock__, cflags);
            return false;
        }
        u64 *pdpt = (u64 *)(pml4[pml4_idx] & PTE_ADDR_MASK);
        if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
        {
            spin_unlock_irqrestore(&cow_lock__, cflags);
            if (try_demand_user_page(pml4, page, is_write))
                continue;
            return false;
        }
        if (!(pdpt[pdpt_idx] & PAGE_USER))
        {
            spin_unlock_irqrestore(&cow_lock__, cflags);
            return false;
        }
        u64 *pd = (u64 *)(pdpt[pdpt_idx] & PTE_ADDR_MASK);
        if (pd[pd_idx] & (1ULL << 7))
        {
            bool ok = (pd[pd_idx] & PAGE_USER) && (!is_write || (pd[pd_idx] & PAGE_WRITE));
            spin_unlock_irqrestore(&cow_lock__, cflags);
            if (!ok)
                return false;
            continue;
        }
        if (!(pd[pd_idx] & PAGE_PRESENT))
        {
            spin_unlock_irqrestore(&cow_lock__, cflags);
            if (try_demand_user_page(pml4, page, is_write))
                continue;
            return false;
        }
        if (!(pd[pd_idx] & PAGE_USER))
        {
            spin_unlock_irqrestore(&cow_lock__, cflags);
            return false;
        }
        u64 *pt = (u64 *)(pd[pd_idx] & PTE_ADDR_MASK);
        if (!(pt[pt_idx] & PAGE_PRESENT))
        {
            bool is_prot_none = (pt[pt_idx] & PAGE_PROT_NONE) != 0;
            spin_unlock_irqrestore(&cow_lock__, cflags);
            if (is_prot_none)
                return false;
            if (try_demand_user_page(pml4, page, is_write))
                continue;
            return false;
        }
        if (!(pt[pt_idx] & PAGE_USER))
        {
            spin_unlock_irqrestore(&cow_lock__, cflags);
            return false;
        }
        if (is_write && !(pt[pt_idx] & PAGE_WRITE))
        {
            bool is_cow = (pt[pt_idx] & PAGE_COW) != 0;
            spin_unlock_irqrestore(&cow_lock__, cflags);
            if (is_cow)
            {
                if (!vmm__handle_cow(pml4, page))
                    return false;
                continue;
            }
            return false;
        }
        spin_unlock_irqrestore(&cow_lock__, cflags);
    }
    return true;
}
static void *vmm__map_mmio_flags(u64 phys_addr, u64 size, u64 mflags)
{
    if (!kern_pml4__ || size == 0)
        return 0;
    u64 phys_base = phys_addr & ~0xFFFULL;
    u64 off = phys_addr & 0xFFFULL;
    u64 map_len = (off + size + 4095ULL) & ~0xFFFULL;
    if (map_len < size || map_len == 0)
        return 0;
    irq_flags_t flags;
    spin_lock_irqsave(&mmio_lock__, &flags);
    u64 va_base = mmio_next_va__;
    if (va_base + map_len < va_base || va_base + map_len > 0x10000000000ULL)
    {
        spin_unlock_irqrestore(&mmio_lock__, flags);
        return 0;
    }
    u64 old_next = mmio_next_va__;
    mmio_next_va__ += map_len + PAGE_SIZE;
    u64 mapped_end = 0;
    bool is_failed = false;
    irq_flags_t cflags;
    spin_lock_irqsave(&cow_lock__, &cflags);
    for (u64 p = 0; p < map_len; p += PAGE_SIZE)
    {
        if (!vmm__map_page_locked(kern_pml4__, va_base + p, phys_base + p, mflags, 0, 0))
        {
            mapped_end = p;
            is_failed = true;
            break;
        }
    }
    spin_unlock_irqrestore(&cow_lock__, cflags);
    if (is_failed)
    {
        mmio_next_va__ = old_next;
        spin_unlock_irqrestore(&mmio_lock__, flags);
        vmm__unmap_range(kern_pml4__, va_base, mapped_end / PAGE_SIZE);
        return 0;
    }
    spin_unlock_irqrestore(&mmio_lock__, flags);
    smp__tlb_shootdown((u64)kern_pml4__, 0);
    return (void *)(va_base + off);
}
void *vmm__map_mmio(u64 phys_addr, u64 size)
{
    u64 mflags = PAGE_PRESENT | PAGE_WRITE | PAGE_NX | PAGE_PCD | PAGE_PWT | PAGE_MMIO;
    return vmm__map_mmio_flags(phys_addr, size, mflags);
}
void *vmm__map_wc(u64 phys_addr, u64 size)
{
    u64 mflags = PAGE_PRESENT | PAGE_WRITE | PAGE_NX | PAGE_PWT | PAGE_MMIO;
    return vmm__map_mmio_flags(phys_addr, size, mflags);
}
bool is_vmm_vmalloc_ready(void)
{
    return kern_pml4__ != 0 && (kern_pml4__[2] & PAGE_PRESENT) != 0;
}
static u64 vmalloc__take_va(u64 span_pages)
{
    if (span_pages == 0 || span_pages > ((VMALLOC_END - VMALLOC_BASE) / PAGE_SIZE))
        return 0;
    u64 va = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&vmalloc_lock__, &flags);
    int best = -1;
    u64 best_sz = ~0ULL;
    for (int i = 0; i < vmalloc_hole_cnt__; i++)
    {
        if (vmalloc_holes__[i].pages_ >= span_pages && vmalloc_holes__[i].pages_ < best_sz)
        {
            best = i;
            best_sz = vmalloc_holes__[i].pages_;
            if (best_sz == span_pages)
                break;
        }
    }
    if (best >= 0)
    {
        va = vmalloc_holes__[best].base_;
        if (vmalloc_holes__[best].pages_ == span_pages)
        {
            vmalloc_hole_cnt__--;
            vmalloc_holes__[best] = vmalloc_holes__[vmalloc_hole_cnt__];
        }
        else
        {
            vmalloc_holes__[best].base_ += span_pages * PAGE_SIZE;
            vmalloc_holes__[best].pages_ -= span_pages;
        }
    }
    else
    {
        u64 bytes = span_pages * PAGE_SIZE;
        if (vmalloc_next_va__ <= VMALLOC_END - bytes)
        {
            va = vmalloc_next_va__;
            vmalloc_next_va__ += bytes;
        }
    }
    spin_unlock_irqrestore(&vmalloc_lock__, flags);
    return va;
}
static void vmalloc__put_va(u64 base, u64 span_pages)
{
    if (base < VMALLOC_BASE || base >= VMALLOC_END || span_pages == 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&vmalloc_lock__, &flags);
    u64 end = base + span_pages * PAGE_SIZE;
    for (int i = 0; i < vmalloc_hole_cnt__;)
    {
        u64 h_base = vmalloc_holes__[i].base_;
        u64 h_end = h_base + vmalloc_holes__[i].pages_ * PAGE_SIZE;
        if (h_end == base)
        {
            base = h_base;
            span_pages += vmalloc_holes__[i].pages_;
            vmalloc_hole_cnt__--;
            vmalloc_holes__[i] = vmalloc_holes__[vmalloc_hole_cnt__];
            continue;
        }
        if (end == h_base)
        {
            end = h_end;
            span_pages += vmalloc_holes__[i].pages_;
            vmalloc_hole_cnt__--;
            vmalloc_holes__[i] = vmalloc_holes__[vmalloc_hole_cnt__];
            continue;
        }
        i++;
    }
    if (end == vmalloc_next_va__)
    {
        vmalloc_next_va__ = base;
    }
    else if (vmalloc_hole_cnt__ < VMALLOC_MAX_HOLES)
    {
        vmalloc_holes__[vmalloc_hole_cnt__].base_ = base;
        vmalloc_holes__[vmalloc_hole_cnt__].pages_ = span_pages;
        vmalloc_hole_cnt__++;
    }
    spin_unlock_irqrestore(&vmalloc_lock__, flags);
}
static bool vmalloc__ensure_pt_range(u64 base_va, u64 num_pages, u32 pmm_flags)
{
    u64 inter_flags = PAGE_PRESENT | PAGE_WRITE;
    u64 end_va = base_va + num_pages * PAGE_SIZE;
    u64 cur_va = base_va & ~0x1FFFFFULL;
    while (cur_va < end_va)
    {
        u64 pml4_idx = (cur_va >> 39) & 0x1FFULL;
        u64 pdpt_idx = (cur_va >> 30) & 0x1FFULL;
        u64 pd_idx = (cur_va >> 21) & 0x1FFULL;
        for (;;)
        {
            irq_flags_t flags;
            spin_lock_irqsave(&cow_lock__, &flags);
            if (!(kern_pml4__[pml4_idx] & PAGE_PRESENT))
            {
                spin_unlock_irqrestore(&cow_lock__, flags);
                return false;
            }
            u64 *pdpt = (u64 *)(kern_pml4__[pml4_idx] & PTE_ADDR_MASK);
            if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
            {
                spin_unlock_irqrestore(&cow_lock__, flags);
                u64 *pd = (u64 *)pmm__malloc_page_flags(pmm_flags);
                if (!pd)
                    return false;
                spin_lock_irqsave(&cow_lock__, &flags);
                if (!(pdpt[pdpt_idx] & PAGE_PRESENT))
                {
                    pdpt[pdpt_idx] = ((u64)pd & PTE_ADDR_MASK) | inter_flags;
                }
                else
                {
                    spin_unlock_irqrestore(&cow_lock__, flags);
                    pmm__mfree_page(pd);
                    continue;
                }
            }
            u64 *pd = (u64 *)(pdpt[pdpt_idx] & PTE_ADDR_MASK);
            if (!(pd[pd_idx] & PAGE_PRESENT))
            {
                spin_unlock_irqrestore(&cow_lock__, flags);
                u64 *pt = (u64 *)pmm__malloc_page_flags(pmm_flags);
                if (!pt)
                    return false;
                spin_lock_irqsave(&cow_lock__, &flags);
                if (!(pd[pd_idx] & PAGE_PRESENT))
                {
                    pd[pd_idx] = ((u64)pt & PTE_ADDR_MASK) | inter_flags;
                }
                else
                {
                    spin_unlock_irqrestore(&cow_lock__, flags);
                    pmm__mfree_page(pt);
                    continue;
                }
            }
            spin_unlock_irqrestore(&cow_lock__, flags);
            break;
        }
        cur_va += 0x200000ULL;
    }
    return true;
}
static void vmalloc__unmap_now(u64 va, u64 num_pages)
{
    u64 free_buf[256];
    u64 done = 0;
    while (done < num_pages)
    {
        u64 batch = num_pages - done;
        if (batch > 256ULL)
            batch = 256ULL;
        u64 free_cnt = 0;
        bool was_present = false;
        irq_flags_t flags;
        spin_lock_irqsave(&cow_lock__, &flags);
        for (u64 i = 0; i < batch; i++)
        {
            u64 *pte = vmm__pt_slot_locked(kern_pml4__, va + (done + i) * PAGE_SIZE);
            if (!pte || !(*pte & PAGE_PRESENT))
                continue;
            u64 old_pte = *pte;
            *pte = 0;
            was_present = true;
            u64 paddr = old_pte & PTE_ADDR_MASK;
            if (paddr && !(old_pte & PAGE_MMIO))
                free_buf[free_cnt++] = paddr;
        }
        spin_unlock_irqrestore(&cow_lock__, flags);
        if (was_present)
            smp__tlb_shootdown_range((u64)kern_pml4__, va + done * PAGE_SIZE, batch);
        for (u64 k = 0; k < free_cnt; k++)
            pmm__mfree_page((void *)free_buf[k]);
        done += batch;
    }
    vmalloc__put_va(va, num_pages + 1ULL);
}
static void vmalloc__drain_deferred(void)
{
    if (!is_irq_enabled())
        return;
    if (__atomic_load_n(&vmalloc_defer_cnt__, __ATOMIC_RELAXED) == 0)
        return;
    for (;;)
    {
        struct vmalloc_hole item = {0, 0};
        irq_flags_t flags;
        spin_lock_irqsave(&vmalloc_lock__, &flags);
        if (vmalloc_defer_cnt__ > 0)
            item = vmalloc_defer__[--vmalloc_defer_cnt__];
        spin_unlock_irqrestore(&vmalloc_lock__, flags);
        if (item.pages_ == 0)
            break;
        vmalloc__unmap_now(item.base_, item.pages_);
    }
}
void *vmm__vmalloc(u64 num_pages)
{
    if (!is_vmm_vmalloc_ready() || num_pages == 0 || num_pages > 32769ULL)
        return 0;
    vmalloc__drain_deferred();
    u64 va = vmalloc__take_va(num_pages + 1ULL);
    if (!va)
        return 0;
    u32 pmm_flags = is_irq_enabled() ? 0U : PMM_NO_RECLAIM;
    if (!vmalloc__ensure_pt_range(va, num_pages, pmm_flags))
    {
        vmalloc__put_va(va, num_pages + 1ULL);
        return 0;
    }
    for (u64 i = 0; i < num_pages; i++)
    {
        void *phys = pmm__malloc_page_flags(pmm_flags);
        if (!phys)
        {
            if (is_irq_enabled())
            {
                vmalloc__unmap_now(va, i);
                vmalloc__put_va(va + (i + 1ULL) * PAGE_SIZE, num_pages - i);
            }
            else
            {
                irq_flags_t df;
                spin_lock_irqsave(&vmalloc_lock__, &df);
                if (vmalloc_defer_cnt__ < VMALLOC_MAX_DEFER)
                {
                    vmalloc_defer__[vmalloc_defer_cnt__].base_ = va;
                    vmalloc_defer__[vmalloc_defer_cnt__].pages_ = num_pages;
                    vmalloc_defer_cnt__++;
                }
                spin_unlock_irqrestore(&vmalloc_lock__, df);
            }
            return 0;
        }
        irq_flags_t flags;
        spin_lock_irqsave(&cow_lock__, &flags);
        u64 *slot = vmm__pt_slot_locked(kern_pml4__, va + i * PAGE_SIZE);
        if (slot)
            *slot = ((u64)phys & PTE_ADDR_MASK) | PAGE_PRESENT | PAGE_WRITE | PAGE_NX;
        spin_unlock_irqrestore(&cow_lock__, flags);
    }
    return (void *)va;
}
void vmm__vfree(void *ptr, u64 num_pages)
{
    if (!ptr || num_pages == 0 || !is_vmm_vmalloc_ready())
        return;
    u64 va = (u64)ptr;
    if (va < VMALLOC_BASE || va >= VMALLOC_END || (va & 0xFFFULL) != 0)
        return;
    if (!is_irq_enabled())
    {
        irq_flags_t flags;
        spin_lock_irqsave(&vmalloc_lock__, &flags);
        if (vmalloc_defer_cnt__ < VMALLOC_MAX_DEFER)
        {
            vmalloc_defer__[vmalloc_defer_cnt__].base_ = va;
            vmalloc_defer__[vmalloc_defer_cnt__].pages_ = num_pages;
            vmalloc_defer_cnt__++;
            spin_unlock_irqrestore(&vmalloc_lock__, flags);
            return;
        }
        spin_unlock_irqrestore(&vmalloc_lock__, flags);
    }
    vmalloc__unmap_now(va, num_pages);
    vmalloc__drain_deferred();
}

// end