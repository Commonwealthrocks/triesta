// tin_mem.c
// last updated: 26/12/2026
#include "tin/tin_obj.h"
#include "arch/smp.h"
#include "arch/tsc.h"
#include "core/futex.h"
#include "core/lock.h"
#include "core/task.h"
#include "crypto/random.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "posix/errno.h"
#include "syscalls/uaccess.h"
#define TIN_MMAP_MIN_ADDR 0x1000000000ULL
#define TIN_MMAP_MAX_ADDR 0x2000000000ULL
#define TIN_MMAP_MAX_LEN (4096ULL * 1024ULL * 1024ULL)
struct tin_shm_obj
{
    struct tin_kobj base_;
    smp_spinlock_t lock__;
    u64 *pages_;
    u64 num_pages_;
    u64 byte_len_;
    u32 write_map_cnt_;
    bool sealed_;
};
struct tin_vm_region
{
    u64 start_;
    u64 end_;
    u32 prot_;
    bool is_priv_anon_;
    bool ever_exec_;
    bool is_sysinfo_;
    bool allow_shm_write_;
    struct tin_shm_obj *shm_;
    struct tin_vm_region *next_;
};
static smp_spinlock_t sysinfo_init_lock__ = SMP_SPINLOCK_INIT;
static void *sysinfo_page__ = 0;
static volatile bool sysinfo_ready__ = false;
static void tin_shm__destroy(struct tin_kobj *obj)
{
    struct tin_shm_obj *shm = (struct tin_shm_obj *)obj;
    if (!shm)
        return;
    if (shm->pages_)
    {
        for (u64 i = 0; i < shm->num_pages_; i++)
        {
            if (shm->pages_[i])
                pmm__mfree_page((void *)shm->pages_[i]);
        }
        mfree_kern(shm->pages_);
        shm->pages_ = 0;
    }
    mfree_kern(shm);
}
static const struct tin_kobj_ops tin_shm_ops__ = {
    .destroy_ = tin_shm__destroy,
    .is_ready_ = 0};
static bool shm__try_inc_write_cnt(struct tin_shm_obj *shm)
{
    if (!shm)
        return false;
    irq_flags_t f;
    spin_lock_irqsave(&shm->lock__, &f);
    if (shm->sealed_)
    {
        spin_unlock_irqrestore(&shm->lock__, f);
        return false;
    }
    shm->write_map_cnt_++;
    spin_unlock_irqrestore(&shm->lock__, f);
    return true;
}
static void shm__adj_write_cnt(struct tin_shm_obj *shm, int delta)
{
    if (!shm)
        return;
    irq_flags_t f;
    spin_lock_irqsave(&shm->lock__, &f);
    if (delta > 0)
        shm->write_map_cnt_ += (u32)delta;
    else if (delta < 0 && shm->write_map_cnt_ >= (u32)(-delta))
        shm->write_map_cnt_ -= (u32)(-delta);
    else if (delta < 0)
        shm->write_map_cnt_ = 0;
    spin_unlock_irqrestore(&shm->lock__, f);
}
static void region__release_shm(struct tin_vm_region *reg)
{
    if (!reg || !reg->shm_)
        return;
    if (reg->prot_ & TIN_ABI_PROT_WRITE)
        shm__adj_write_cnt(reg->shm_, -1);
    tin_kobj__unref(&reg->shm_->base_);
    reg->shm_ = 0;
}
void tin_mem__release_vm(struct task_vm *vm)
{
    if (!vm)
        return;
    struct tin_vm_region *cur = vm->tin_regions_;
    vm->tin_regions_ = 0;
    vm->tin_sysinfo_va_ = 0;
    while (cur)
    {
        struct tin_vm_region *nxt = cur->next_;
        region__release_shm(cur);
        mfree_kern(cur);
        cur = nxt;
    }
}
int tin_mem__clone_vm(struct task_vm *dst, struct task_vm *src)
{
    if (!dst || !src)
        return 0;
    dst->tin_sysinfo_va_ = src->tin_sysinfo_va_;
    struct tin_vm_region **tail = &dst->tin_regions_;
    struct tin_vm_region *cur = src->tin_regions_;
    while (cur)
    {
        struct tin_vm_region *copy = (struct tin_vm_region *)malloc_kern(sizeof(*copy));
        if (!copy)
        {
            tin_mem__release_vm(dst);
            return -err_nomem;
        }
        *copy = *cur;
        copy->next_ = 0;
        if (copy->shm_)
        {
            tin_kobj__ref(&copy->shm_->base_);
            if (copy->prot_ & TIN_ABI_PROT_WRITE)
                shm__adj_write_cnt(copy->shm_, 1);
        }
        *tail = copy;
        tail = &copy->next_;
        cur = cur->next_;
    }
    return 0;
}
// locked vm->vm_lock__ ->
static struct tin_vm_region *find_covering_region(struct task_vm *vm, u64 start, u64 end)
{
    struct tin_vm_region *cur = vm->tin_regions_;
    while (cur)
    {
        if (start >= cur->start_ && end <= cur->end_)
            return cur;
        cur = cur->next_;
    }
    return 0;
}
// locked vm->vm_lock__ ->
static bool has_overlapping_region(struct task_vm *vm, u64 start, u64 end)
{
    struct tin_vm_region *cur = vm->tin_regions_;
    while (cur)
    {
        if (cur->start_ < end && start < cur->end_)
            return true;
        cur = cur->next_;
    }
    return false;
}
// locked vm->vm_lock__ ->
static int split_region_for_range(struct task_vm *vm, struct tin_vm_region *reg, u64 start, u64 end)
{
    struct tin_vm_region *left = 0;
    struct tin_vm_region *right = 0;
    if (start > reg->start_)
    {
        left = (struct tin_vm_region *)malloc_kern(sizeof(*left));
        if (!left)
            return -err_nomem;
    }
    if (end < reg->end_)
    {
        right = (struct tin_vm_region *)malloc_kern(sizeof(*right));
        if (!right)
        {
            if (left)
                mfree_kern(left);
            return -err_nomem;
        }
    }
    if (left)
    {
        *left = *reg;
        left->start_ = reg->start_;
        left->end_ = start;
        if (left->shm_)
        {
            tin_kobj__ref(&left->shm_->base_);
            if (left->prot_ & TIN_ABI_PROT_WRITE)
                shm__adj_write_cnt(left->shm_, 1);
        }
        left->next_ = vm->tin_regions_;
        vm->tin_regions_ = left;
        reg->start_ = start;
    }
    if (right)
    {
        *right = *reg;
        right->start_ = end;
        right->end_ = reg->end_;
        if (right->shm_)
        {
            tin_kobj__ref(&right->shm_->base_);
            if (right->prot_ & TIN_ABI_PROT_WRITE)
                shm__adj_write_cnt(right->shm_, 1);
        }
        right->next_ = vm->tin_regions_;
        vm->tin_regions_ = right;
        reg->end_ = end;
    }
    return 0;
}
// locked vm->vm_lock__ ->
static int check_region_protect(struct tin_vm_region *reg, u32 new_prot)
{
    if ((new_prot & ~TIN_ABI_PROT_ALL) != 0)
        return -err_inval;
    if ((new_prot & (TIN_ABI_PROT_WRITE | TIN_ABI_PROT_EXEC)) == (TIN_ABI_PROT_WRITE | TIN_ABI_PROT_EXEC))
        return -err_inval;
    if (reg->is_sysinfo_)
        return -err_perm;
    if ((new_prot & TIN_ABI_PROT_EXEC) && !reg->is_priv_anon_)
        return -err_perm;
    if ((new_prot & TIN_ABI_PROT_WRITE) && reg->ever_exec_)
        return -err_perm;
    if (reg->shm_ && (new_prot & TIN_ABI_PROT_WRITE))
    {
        if (!reg->allow_shm_write_)
            return -err_perm;
        if (!(reg->prot_ & TIN_ABI_PROT_WRITE))
        {
            irq_flags_t f;
            spin_lock_irqsave(&reg->shm_->lock__, &f);
            bool sealed = reg->shm_->sealed_;
            spin_unlock_irqrestore(&reg->shm_->lock__, f);
            if (sealed)
                return -err_perm;
        }
    }
    return 0;
}
// locked vm->vm_lock__ ->
int tin_mem__begin_mprotect(struct task_vm *vm, u64 addr, u64 len, bool allow_write, bool allow_exec, u32 *out_prev_prot, bool *out_has_tin)
{
    if (out_prev_prot)
        *out_prev_prot = 0;
    if (out_has_tin)
        *out_has_tin = false;
    if (!vm)
        return 0;
    u64 start = addr;
    u64 end = addr + len;
    if (end <= start)
        return -err_inval;
    struct tin_vm_region *reg = find_covering_region(vm, start, end);
    if (!reg)
    {
        if (has_overlapping_region(vm, start, end))
            return -err_perm;
        return 0;
    }
    u32 new_prot = TIN_ABI_PROT_READ;
    if (allow_write)
        new_prot |= TIN_ABI_PROT_WRITE;
    if (allow_exec)
        new_prot |= TIN_ABI_PROT_EXEC;
    int rc = check_region_protect(reg, new_prot);
    if (rc != 0)
        return rc;
    bool had_w = (reg->prot_ & TIN_ABI_PROT_WRITE) != 0;
    bool has_inc_w = false;
    if (reg->shm_ && !had_w && allow_write)
    {
        if (!shm__try_inc_write_cnt(reg->shm_))
            return -err_perm;
        has_inc_w = true;
    }
    rc = split_region_for_range(vm, reg, start, end);
    if (rc != 0)
    {
        if (has_inc_w)
            shm__adj_write_cnt(reg->shm_, -1);
        return rc;
    }
    if (out_prev_prot)
        *out_prev_prot = reg->prot_;
    if (out_has_tin)
        *out_has_tin = true;
    reg->prot_ = new_prot;
    if (allow_exec)
        reg->ever_exec_ = true;
    return 0;
}
// locked vm->vm_lock__ ->
void tin_mem__finish_mprotect(struct task_vm *vm, u64 addr, u64 len, u32 prev_prot, bool allow_write, bool is_ok)
{
    if (!vm)
        return;
    u64 start = addr;
    u64 end = addr + len;
    struct tin_vm_region *reg = find_covering_region(vm, start, end);
    if (!reg)
        return;
    bool prev_w = (prev_prot & TIN_ABI_PROT_WRITE) != 0;
    if (is_ok)
    {
        // drop write_map_cnt only after ptes are non-writable
        if (reg->shm_ && prev_w && !allow_write)
            shm__adj_write_cnt(reg->shm_, -1);
        return;
    }
    if (reg->shm_ && !prev_w && allow_write)
        shm__adj_write_cnt(reg->shm_, -1);
    reg->prot_ = prev_prot;
}
int tin_mem__on_munmap(struct task_vm *vm, u64 addr, u64 len)
{
    if (!vm || len == 0)
        return 0;
    u64 start = addr;
    u64 end = addr + len;
    if (end <= start)
        return -err_inval;
    struct tin_vm_region **pp = &vm->tin_regions_;
    while (*pp)
    {
        struct tin_vm_region *cur = *pp;
        if (cur->start_ >= end || cur->end_ <= start)
        {
            pp = &cur->next_;
            continue;
        }
        if (cur->start_ < start && cur->end_ > end)
        {
            struct tin_vm_region *right = (struct tin_vm_region *)malloc_kern(sizeof(*right));
            if (!right)
                return -err_nomem;
            *right = *cur;
            right->start_ = end;
            if (right->shm_)
            {
                tin_kobj__ref(&right->shm_->base_);
                if (right->prot_ & TIN_ABI_PROT_WRITE)
                    shm__adj_write_cnt(right->shm_, 1);
            }
            right->next_ = cur->next_;
            cur->next_ = right;
            cur->end_ = start;
            if (vm->tin_sysinfo_va_ >= start && vm->tin_sysinfo_va_ < end)
                vm->tin_sysinfo_va_ = 0;
            pp = &cur->next_;
            continue;
        }
        if (cur->start_ < start)
        {
            cur->end_ = start;
            if (vm->tin_sysinfo_va_ >= start && vm->tin_sysinfo_va_ < end)
                vm->tin_sysinfo_va_ = 0;
            pp = &cur->next_;
            continue;
        }
        if (cur->end_ > end)
        {
            cur->start_ = end;
            if (vm->tin_sysinfo_va_ >= start && vm->tin_sysinfo_va_ < end)
                vm->tin_sysinfo_va_ = 0;
            pp = &cur->next_;
            continue;
        }
        if (cur->is_sysinfo_)
            vm->tin_sysinfo_va_ = 0;
        *pp = cur->next_;
        region__release_shm(cur);
        mfree_kern(cur);
    }
    return 0;
}
static int vm__alloc_va_locked(struct task_vm *vm, u64 aligned_len, u64 *out_va)
{
    return mmap__alloc_va_locked(vm, aligned_len, 0U, VMA_FLAG_TIN, out_va);
}
u64 sys_tin__mem_map(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->vm_ || !cur_task->vm_->cr3_)
        return (u64)-err_perm;
    struct tin_mem_map_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (!req.out_addr_)
        return (u64)-err_fault;
    void *zero_out = 0;
    if (uaccess__to_user(req.out_addr_, &zero_out, sizeof(zero_out)) != 0)
        return (u64)-err_fault;
    if ((req.flags_ & ~TIN_ABI_MEM_ALL) != 0)
        return (u64)-err_inval;
    bool is_priv = (req.flags_ & TIN_ABI_MEM_PRIVATE) != 0;
    bool is_shm = (req.flags_ & TIN_ABI_MEM_SHARED) != 0;
    if (is_priv == is_shm)
        return (u64)-err_inval;
    if ((req.prot_ & ~TIN_ABI_PROT_ALL) != 0)
        return (u64)-err_inval;
    if ((req.prot_ & (TIN_ABI_PROT_WRITE | TIN_ABI_PROT_EXEC)) == (TIN_ABI_PROT_WRITE | TIN_ABI_PROT_EXEC))
        return (u64)-err_inval;
    if (req.len_ == 0 || req.len_ > TIN_MMAP_MAX_LEN || (req.off_ & 0xFFFULL) != 0)
        return (u64)-err_inval;
    u64 aligned_len = (req.len_ + 4095ULL) & ~4095ULL;
    u64 num_pages = aligned_len / 4096ULL;
    struct tin_shm_obj *shm = 0;
    u64 start_pg = req.off_ / 4096ULL;
    bool allow_shm_w = false;
    if (is_priv)
    {
        if (req.shm_h_ != TIN_HANDLE_INVALID || req.off_ != 0)
            return (u64)-err_inval;
    }
    else
    {
        if (req.prot_ & TIN_ABI_PROT_EXEC)
            return (u64)-err_perm;
        struct hnd_table *tbl = tin_hnd__ensure_cur_table();
        if (!tbl)
            return (u64)-err_badf;
        tin_rights need = 0;
        if (req.prot_ & TIN_ABI_PROT_READ)
            need |= TIN_RIGHT_MAP_R;
        if (req.prot_ & TIN_ABI_PROT_WRITE)
            need |= TIN_RIGHT_MAP_W;
        struct tin_kobj *obj = 0;
        tin_rights granted = 0;
        rc = hnd__get(tbl, req.shm_h_, _tin_kind_shm, need, &obj, &granted, 0);
        if (rc != 0)
            return (u64)rc;
        shm = (struct tin_shm_obj *)obj;
        allow_shm_w = (granted & TIN_RIGHT_MAP_W) != 0;
        if (start_pg > shm->num_pages_ || num_pages > shm->num_pages_ - start_pg)
        {
            tin_kobj__unref(obj);
            return (u64)-err_inval;
        }
    }
    struct tin_vm_region *reg = (struct tin_vm_region *)malloc_kern(sizeof(*reg));
    if (!reg)
    {
        if (shm)
            tin_kobj__unref(&shm->base_);
        return (u64)-err_nomem;
    }
    memset(reg, 0, sizeof(*reg));
    struct task_vm *vm = cur_task->vm_;
    irq_flags_t vm_flags;
    spin_lock_irqsave(&vm->vm_lock__, &vm_flags);
    u64 vaddr = 0;
    rc = vm__alloc_va_locked(vm, aligned_len, &vaddr);
    if (rc != 0)
    {
        spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
        mfree_kern(reg);
        if (shm)
            tin_kobj__unref(&shm->base_);
        return (u64)rc;
    }
    bool writable = (req.prot_ & TIN_ABI_PROT_WRITE) != 0;
    if (shm && writable && !shm__try_inc_write_cnt(shm))
    {
        mmap__remove_vma_locked(vm, vaddr, aligned_len);
        spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
        mfree_kern(reg);
        tin_kobj__unref(&shm->base_);
        return (u64)-err_perm;
    }
    u64 vmm_flags = PAGE_USER | (is_shm ? PAGE_SHARED : 0ULL);
    if (writable)
        vmm_flags |= PAGE_WRITE;
    if (!(req.prot_ & TIN_ABI_PROT_EXEC))
        vmm_flags |= PAGE_NX;
    for (u64 i = 0; i < num_pages; i++)
    {
        u64 paddr = 0;
        if (is_priv)
        {
            void *p = pmm__malloc_page_flags(PMM_NO_RECLAIM);
            if (!p)
            {
                for (u64 j = 0; j < i; j++)
                    vmm__unmap_page((u64 *)vm->cr3_, vaddr + j * 4096ULL);
                mmap__remove_vma_locked(vm, vaddr, aligned_len);
                spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
                mfree_kern(reg);
                return (u64)-err_nomem;
            }
            memset(p, 0, 4096);
            paddr = (u64)p;
        }
        else
        {
            paddr = shm->pages_[start_pg + i];
            pmm__inc_ref(paddr);
        }
        if (!vmm__map_page((u64 *)vm->cr3_, vaddr + i * 4096ULL, paddr, vmm_flags))
        {
            pmm__mfree_page((void *)paddr);
            for (u64 j = 0; j < i; j++)
                vmm__unmap_page((u64 *)vm->cr3_, vaddr + j * 4096ULL);
            mmap__remove_vma_locked(vm, vaddr, aligned_len);
            if (shm && writable)
                shm__adj_write_cnt(shm, -1);
            spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
            mfree_kern(reg);
            if (shm)
                tin_kobj__unref(&shm->base_);
            return (u64)-err_nomem;
        }
    }
    reg->start_ = vaddr;
    reg->end_ = vaddr + aligned_len;
    reg->prot_ = req.prot_;
    reg->is_priv_anon_ = is_priv;
    reg->ever_exec_ = (req.prot_ & TIN_ABI_PROT_EXEC) != 0;
    reg->is_sysinfo_ = false;
    reg->allow_shm_write_ = allow_shm_w;
    reg->shm_ = shm;
    reg->next_ = vm->tin_regions_;
    vm->tin_regions_ = reg;
    spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
    void *mapped_ptr = (void *)vaddr;
    if (uaccess__to_user(req.out_addr_, &mapped_ptr, sizeof(mapped_ptr)) != 0)
    {
        vmm__unmap_range((u64 *)vm->cr3_, vaddr, num_pages);
        spin_lock_irqsave(&vm->vm_lock__, &vm_flags);
        tin_mem__on_munmap(vm, vaddr, aligned_len);
        mmap__remove_vma_locked(vm, vaddr, aligned_len);
        spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__mem_unmap(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u64 addr = arg1;
    u64 len = arg2;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->vm_ || !cur_task->vm_->cr3_)
        return (u64)-err_perm;
    if ((addr & 0xFFFULL) != 0 || len == 0 || len > TIN_MMAP_MAX_LEN)
        return (u64)-err_inval;
    if (addr < TIN_MMAP_MIN_ADDR || len > (TIN_MMAP_MAX_ADDR - addr))
        return (u64)-err_inval;
    u64 aligned_len = (len + 4095ULL) & ~4095ULL;
    u64 num_pages = aligned_len / 4096ULL;
    struct task_vm *vm = cur_task->vm_;
    irq_flags_t vm_flags;
    spin_lock_irqsave(&vm->vm_lock__, &vm_flags);
    mmap__remove_vma_locked(vm, addr, aligned_len);
    spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
    vmm__unmap_range((u64 *)vm->cr3_, addr, num_pages);
    spin_lock_irqsave(&vm->vm_lock__, &vm_flags);
    int um_res = tin_mem__on_munmap(vm, addr, aligned_len);
    spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
    return (u64)um_res;
}
u64 sys_tin__mem_protect(u64 arg1, u64 arg2, u64 arg3)
{
    u64 addr = arg1;
    u64 len = arg2;
    u32 prot = (u32)arg3;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->vm_ || !cur_task->vm_->cr3_)
        return (u64)-err_perm;
    if ((prot & ~TIN_ABI_PROT_ALL) != 0)
        return (u64)-err_inval;
    if ((prot & (TIN_ABI_PROT_WRITE | TIN_ABI_PROT_EXEC)) == (TIN_ABI_PROT_WRITE | TIN_ABI_PROT_EXEC))
        return (u64)-err_inval;
    if ((addr & 0xFFFULL) != 0 || len == 0 || len > TIN_MMAP_MAX_LEN)
        return (u64)-err_inval;
    if (addr < 0x400000000ULL || addr > 0x8000000000ULL || len > (0x8000000000ULL - addr))
        return (u64)-err_nomem;
    u64 aligned_len = (len + 4095ULL) & ~4095ULL;
    u64 num_pages = aligned_len / 4096ULL;
    u64 start = addr;
    u64 end = addr + aligned_len;
    struct task_vm *vm = cur_task->vm_;
    irq_flags_t vm_flags;
    spin_lock_irqsave(&vm->vm_lock__, &vm_flags);
    struct tin_vm_region *reg = find_covering_region(vm, start, end);
    if (!reg)
    {
        u64 cr3 = vm->cr3_;
        spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
        bool is_ok = is_user_mem_ok((u64 *)cr3, start, aligned_len, false);
        return is_ok ? (u64)-err_perm : (u64)-err_nomem;
    }
    int rc = check_region_protect(reg, prot);
    if (rc != 0)
    {
        spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
        return (u64)rc;
    }
    bool allow_u = (prot & (TIN_ABI_PROT_READ | TIN_ABI_PROT_WRITE | TIN_ABI_PROT_EXEC)) != 0;
    bool allow_w = (prot & TIN_ABI_PROT_WRITE) != 0;
    bool allow_x = (prot & TIN_ABI_PROT_EXEC) != 0;
    bool has_inc_w = false;
    bool had_w = (reg->prot_ & TIN_ABI_PROT_WRITE) != 0;
    if (reg->shm_ && !had_w && allow_w)
    {
        if (!shm__try_inc_write_cnt(reg->shm_))
        {
            spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
            return (u64)-err_perm;
        }
        has_inc_w = true;
    }
    rc = split_region_for_range(vm, reg, start, end);
    if (rc != 0)
    {
        if (has_inc_w)
            shm__adj_write_cnt(reg->shm_, -1);
        spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
        return (u64)rc;
    }
    u32 prev_prot = reg->prot_;
    reg->prot_ = prot;
    if (allow_x)
        reg->ever_exec_ = true;
    spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
    rc = vmm__mprotect_pages_ex((u64 *)vm->cr3_, addr, num_pages, allow_u, allow_w, allow_x);
    spin_lock_irqsave(&vm->vm_lock__, &vm_flags);
    struct tin_vm_region *post = find_covering_region(vm, start, end);
    if (post)
    {
        if (rc == 0)
        {
            if (post->shm_ && had_w && !allow_w)
                shm__adj_write_cnt(post->shm_, -1);
        }
        else
        {
            if (post->shm_ && !had_w && allow_w)
                shm__adj_write_cnt(post->shm_, -1);
            post->prot_ = prev_prot;
        }
    }
    spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
    return (u64)rc;
}
u64 sys_tin__shm_create(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u64 byte_len = arg1;
    tin_handle *user_out = (tin_handle *)arg2;
    if (!user_out)
        return (u64)-err_fault;
    tin_handle zero_h = TIN_HANDLE_INVALID;
    if (uaccess__to_user(user_out, &zero_h, sizeof(zero_h)) != 0)
        return (u64)-err_fault;
    if (byte_len == 0 || byte_len > TIN_MMAP_MAX_LEN)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    u64 num_pages = (byte_len + 4095ULL) / 4096ULL;
    u64 *pages = (u64 *)malloc_kern((usize)(num_pages * sizeof(u64)));
    if (!pages)
        return (u64)-err_nomem;
    memset(pages, 0, (usize)(num_pages * sizeof(u64)));
    for (u64 i = 0; i < num_pages; i++)
    {
        void *p = pmm__malloc_page();
        if (!p)
        {
            for (u64 j = 0; j < i; j++)
                pmm__mfree_page((void *)pages[j]);
            mfree_kern(pages);
            return (u64)-err_nomem;
        }
        memset(p, 0, 4096);
        pages[i] = (u64)p;
    }
    struct tin_shm_obj *shm = (struct tin_shm_obj *)malloc_kern(sizeof(*shm));
    if (!shm)
    {
        for (u64 i = 0; i < num_pages; i++)
            pmm__mfree_page((void *)pages[i]);
        mfree_kern(pages);
        return (u64)-err_nomem;
    }
    memset(shm, 0, sizeof(*shm));
    shm->base_.kind_ = _tin_kind_shm;
    shm->base_.refcount_ = 1;
    shm->base_.ops_ = &tin_shm_ops__;
    shm->lock__ = SMP_SPINLOCK_INIT;
    shm->pages_ = pages;
    shm->num_pages_ = num_pages;
    shm->byte_len_ = byte_len;
    tin_rights rights = TIN_RIGHT_MAP_R | TIN_RIGHT_MAP_W | TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_ADMIN;
    tin_handle out_h = TIN_HANDLE_INVALID;
    int rc = hnd__alloc(tbl, &shm->base_, rights, 0, &out_h);
    tin_kobj__unref(&shm->base_);
    if (rc != 0)
        return (u64)rc;
    if (uaccess__to_user(user_out, &out_h, sizeof(out_h)) != 0)
    {
        hnd__close(tbl, out_h);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__shm_seal(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    tin_handle h = (tin_handle)arg1;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, h, _tin_kind_shm, TIN_RIGHT_ADMIN, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_shm_obj *shm = (struct tin_shm_obj *)obj;
    irq_flags_t f;
    spin_lock_irqsave(&shm->lock__, &f);
    if (shm->write_map_cnt_ > 0)
    {
        spin_unlock_irqrestore(&shm->lock__, f);
        tin_kobj__unref(obj);
        return (u64)-err_busy;
    }
    shm->sealed_ = true;
    spin_unlock_irqrestore(&shm->lock__, f);
    tin_kobj__unref(obj);
    return 0;
}
u64 sys_tin__futex_wait(u64 arg1, u64 arg2, u64 arg3)
{
    u64 uaddr = arg1;
    i32 expected = (i32)arg2;
    u64 timeout_ns = arg3;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->cr3_)
        return (u64)-err_perm;
    if ((uaddr & 3ULL) != 0 || uaddr < 0x400000000ULL || uaddr > (0x8000000000ULL - sizeof(i32)))
        return (u64)-err_fault;
    if (timeout_ns == 0)
    {
        i32 cur_val = 0;
        if (uaccess__from_user(&cur_val, (const void *)uaddr, sizeof(i32)) != 0)
            return (u64)-err_fault;
        return (cur_val == expected) ? (u64)-err_timedout : (u64)-err_again;
    }
    u64 kern_timeout = (timeout_ns == TIN_ABI_WAIT_FOREVER) ? 0ULL : timeout_ns;
    if (kern_timeout > 0xFFFFFFFF00000000ULL)
        kern_timeout = 0xFFFFFFFF00000000ULL;
    return (u64)futex__wait(uaddr, expected, kern_timeout);
}
u64 sys_tin__futex_wake(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u64 uaddr = arg1;
    i32 max_wake = (i32)arg2;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->cr3_)
        return (u64)-err_perm;
    return (u64)futex__wake(uaddr, max_wake);
}
static int ensure_sysinfo_page(void)
{
    if (__atomic_load_n(&sysinfo_ready__, __ATOMIC_ACQUIRE))
        return 0;
    irq_flags_t f;
    spin_lock_irqsave(&sysinfo_init_lock__, &f);
    if (!sysinfo_ready__)
    {
        void *page = pmm__malloc_page_flags(PMM_NO_RECLAIM);
        if (!page)
        {
            spin_unlock_irqrestore(&sysinfo_init_lock__, f);
            return -err_nomem;
        }
        memset(page, 0, PAGE_SIZE);
        struct tin_sysinfo_data *info = (struct tin_sysinfo_data *)page;
        info->magic_ = TIN_ABI_SYSINFO_MAGIC;
        info->version_ = 1U;
        info->page_size_ = PAGE_SIZE;
        info->cpu_count_ = (u32)smp__fetch_online_cpus();
        info->tick_hz_ = 250U;
        info->tsc_khz_ = tsc__fetch_khz();
        info->boot_tsc_ = fetch_rdtsc();
        info->boot_mono_ns_ = tsc__fetch_ns();
        u64 epoch_s = sys_time__fetch_boot_epoch_secs();
        info->realtime_epoch_ns_ = (i64)(epoch_s * 1000000000ULL);
        csprng__fetch_bytes(info->boot_id_, sizeof(info->boot_id_));
        sysinfo_page__ = page;
        __atomic_store_n(&sysinfo_ready__, true, __ATOMIC_RELEASE);
    }
    spin_unlock_irqrestore(&sysinfo_init_lock__, f);
    return 0;
}
u64 sys_tin__sys_info(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    void **user_out = (void **)arg1;
    if (!user_out)
        return (u64)-err_fault;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->vm_ || !cur_task->vm_->cr3_)
        return (u64)-err_perm;
    void *zero_out = 0;
    if (uaccess__to_user(user_out, &zero_out, sizeof(zero_out)) != 0)
        return (u64)-err_fault;
    int rc = ensure_sysinfo_page();
    if (rc != 0)
        return (u64)rc;
    struct task_vm *vm = cur_task->vm_;
    irq_flags_t vm_flags;
    spin_lock_irqsave(&vm->vm_lock__, &vm_flags);
    u64 va = vm->tin_sysinfo_va_;
    if (va == 0)
    {
        struct tin_vm_region *reg = (struct tin_vm_region *)malloc_kern(sizeof(*reg));
        if (!reg)
        {
            spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
            return (u64)-err_nomem;
        }
        memset(reg, 0, sizeof(*reg));
        rc = vm__alloc_va_locked(vm, PAGE_SIZE, &va);
        if (rc != 0)
        {
            spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
            mfree_kern(reg);
            return (u64)rc;
        }
        pmm__inc_ref((u64)sysinfo_page__);
        if (!vmm__map_page((u64 *)vm->cr3_, va, (u64)sysinfo_page__, PAGE_USER | PAGE_SHARED | PAGE_NX))
        {
            pmm__mfree_page(sysinfo_page__);
            mmap__remove_vma_locked(vm, va, PAGE_SIZE);
            spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
            mfree_kern(reg);
            return (u64)-err_nomem;
        }
        reg->start_ = va;
        reg->end_ = va + PAGE_SIZE;
        reg->prot_ = TIN_ABI_PROT_READ;
        reg->is_sysinfo_ = true;
        reg->next_ = vm->tin_regions_;
        vm->tin_regions_ = reg;
        vm->tin_sysinfo_va_ = va;
    }
    spin_unlock_irqrestore(&vm->vm_lock__, vm_flags);
    void *out_ptr = (void *)va;
    if (uaccess__to_user(user_out, &out_ptr, sizeof(out_ptr)) != 0)
        return (u64)-err_fault;
    return 0;
}

// end