// shm.c
// last updated: 17/11/2026
#include "shm.h"
#include "pmm.h"
#include "vmm.h"
#include "core/lock.h"
#include "core/task.h"
#include "dlib/string.h"
#include "posix/errno.h"
struct shm_region
{
    bool is_used_;
    int id_;
    int owner_uid_;
    void *phys_addr_;
    int page_cnt_;
    int ref_cnt_;
};
static struct shm_region shm_tbl__[MAX_SHM_REGIONS];
static smp_spinlock_t shm_lock__ = SMP_SPINLOCK_INIT;
int mk_shm(u64 size)
{
    if (size == 0 || size > 64 * 1024 * 1024ULL)
        return -err_inval;
    int page_cnt = (int)((size + 4095) / 4096);
    void *phys = pmm__malloc_pages(page_cnt);
    if (!phys)
        return -err_nomem;
    memset(phys, 0, (u64)page_cnt * 4096);
    extern struct task *cur_task;
    int owner = cur_task ? cur_task->euid_ : 0;
    irq_flags_t flags;
    spin_lock_irqsave(&shm_lock__, &flags);
    for (int i = 0; i < MAX_SHM_REGIONS; i++)
    {
        if (!shm_tbl__[i].is_used_)
        {
            shm_tbl__[i].is_used_ = true;
            shm_tbl__[i].id_ = i + 1;
            shm_tbl__[i].owner_uid_ = owner;
            shm_tbl__[i].phys_addr_ = phys;
            shm_tbl__[i].page_cnt_ = page_cnt;
            shm_tbl__[i].ref_cnt_ = 1;
            int id = shm_tbl__[i].id_;
            spin_unlock_irqrestore(&shm_lock__, flags);
            return id;
        }
    }
    spin_unlock_irqrestore(&shm_lock__, flags);
    pmm__mfree_pages(phys, page_cnt);
    return -err_nospc;
}
void *shm__map(int shm_id)
{
    if (shm_id <= 0 || shm_id > MAX_SHM_REGIONS)
        return 0;
    extern struct task *cur_task;
    if (!cur_task || !cur_task->cr3_)
        return 0;
    int caller_euid = cur_task->euid_;
    irq_flags_t flags;
    spin_lock_irqsave(&shm_lock__, &flags);
    int idx = shm_id - 1;
    if (!shm_tbl__[idx].is_used_ || (caller_euid != 0 && shm_tbl__[idx].owner_uid_ != caller_euid))
    {
        spin_unlock_irqrestore(&shm_lock__, flags);
        return 0;
    }
    void *phys = shm_tbl__[idx].phys_addr_;
    int pages = shm_tbl__[idx].page_cnt_;
    u64 vaddr = SHM_BASE_VADDR + (u64)shm_id * SHM_SLOT_SIZE;
    u64 *pml4 = (u64 *)cur_task->cr3_;
    u64 *first_pte = vmm__fetch_pte(pml4, vaddr);
    if (first_pte && (*first_pte & PAGE_PRESENT))
    {
        spin_unlock_irqrestore(&shm_lock__, flags);
        return (void *)vaddr;
    }
    int mapped = 0;
    for (int i = 0; i < pages; i++)
    {
        u64 paddr = (u64)phys + (u64)i * 4096;
        if (!vmm__map_page(pml4, vaddr + (u64)i * 4096, paddr, PAGE_PRESENT | PAGE_WRITE | PAGE_USER | PAGE_NX | PAGE_SHARED))
        {
            for (int j = 0; j < mapped; j++)
            {
                vmm__unmap_page(pml4, vaddr + (u64)j * 4096);
                pmm__dec_ref((u64)phys + (u64)j * 4096);
            }
            spin_unlock_irqrestore(&shm_lock__, flags);
            return 0;
        }
        pmm__inc_ref(paddr);
        mapped++;
    }
    spin_unlock_irqrestore(&shm_lock__, flags);
    return (void *)vaddr;
}
int rm_shm(int shm_id)
{
    if (shm_id <= 0 || shm_id > MAX_SHM_REGIONS)
        return -err_inval;
    extern struct task *cur_task;
    int caller_euid = cur_task ? cur_task->euid_ : 0;
    irq_flags_t flags;
    spin_lock_irqsave(&shm_lock__, &flags);
    int idx = shm_id - 1;
    if (!shm_tbl__[idx].is_used_)
    {
        spin_unlock_irqrestore(&shm_lock__, flags);
        return -err_noent;
    }
    if (caller_euid != 0 && shm_tbl__[idx].owner_uid_ != caller_euid)
    {
        spin_unlock_irqrestore(&shm_lock__, flags);
        return -err_perm;
    }
    shm_tbl__[idx].ref_cnt_--;
    if (shm_tbl__[idx].ref_cnt_ <= 0)
    {
        pmm__mfree_pages(shm_tbl__[idx].phys_addr_, shm_tbl__[idx].page_cnt_);
        memset(&shm_tbl__[idx], 0, sizeof(struct shm_region));
    }
    spin_unlock_irqrestore(&shm_lock__, flags);
    return 0;
}

// end