// mmap.c
// last updated: 09/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "core/lock.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "mm/heap.h"
#include "fs/vfs.h"
#include "exec/elf.h"
#include "drivers/terminal.h"
#include "dlib/string.h"
#include "tin/tin_obj.h"
#define PAGE_DIRTY_BIT (1ULL << 6)
struct mmap_shared_region
{
    u64 vaddr_;
    u64 aligned_len_;
    u64 file_len_;
    i64 offset_;
    bool can_write_;
    struct vfs_node *node_;
    struct mmap_shared_region *next_;
};
struct mmap_flush_snap
{
    u64 vaddr_;
    u64 aligned_len_;
    u64 file_len_;
    i64 offset_;
    struct vfs_node *node_;
};
static smp_spinlock_t mmap_shared_lock__ = SMP_SPINLOCK_INIT;
static void flush_shared_snap_range(const struct mmap_flush_snap *reg, u64 *pml4, u64 start, u64 end)
{
    if (!reg || !reg->node_ || !reg->node_->write_ || !pml4)
        return;
    u64 r_start = reg->vaddr_;
    u64 r_end = reg->vaddr_ + reg->aligned_len_;
    if (start > r_start)
        r_start = start;
    if (end > 0 && end < r_end)
        r_end = end;
    bool has_written = false;
    for (u64 pg = r_start; pg < r_end; pg += 4096ULL)
    {
        u64 *pte = vmm__fetch_pte(pml4, pg);
        if (!pte || !(*pte & PAGE_PRESENT) || !(*pte & PAGE_WRITE))
            continue;
        if (!(*pte & PAGE_DIRTY_BIT))
            continue;
        u64 off_in_map = pg - reg->vaddr_;
        if (off_in_map >= reg->file_len_)
            continue;
        u64 rem = reg->file_len_ - off_in_map;
        u32 chunk = (rem > 4096ULL) ? 4096U : (u32)rem;
        u64 paddr = (*pte) & PTE_ADDR_MASK;
        reg->node_->write_(reg->node_, (u64)reg->offset_ + off_in_map, chunk, (const u8 *)paddr);
        *pte &= ~PAGE_DIRTY_BIT;
        has_written = true;
    }
    if (has_written && reg->node_->inode_)
    {
        elf__exec_cache_inval_ino(reg->node_->dev_, reg->node_->inode_);
        elf__dyn_cache_inval_ino(reg->node_->dev_, reg->node_->inode_);
    }
}
void mmap__flush_vm_range(struct task_vm *vm, u64 *pml4, u64 addr, u64 len, bool is_clear_regions)
{
    if (!vm)
        return;
    if (len != 0 && (addr > ~0ULL - len || addr + len > ~0ULL - 4095ULL))
        return;
    u64 q_start = (len == 0) ? 0ULL : (addr & ~0xFFFULL);
    u64 q_end = (len == 0) ? 0ULL : ((addr + len + 4095ULL) & ~0xFFFULL);
    struct mmap_flush_snap snaps[64];
    int nsnaps = 0;
    struct mmap_shared_region *dropped = 0;
    irq_flags_t f;
    spin_lock_irqsave(&mmap_shared_lock__, &f);
    struct mmap_shared_region **pp = &vm->mmap_shared_;
    while (*pp)
    {
        struct mmap_shared_region *cur = *pp;
        bool is_overlap = (len == 0) || (cur->vaddr_ < q_end && (cur->vaddr_ + cur->aligned_len_) > q_start);
        if (is_overlap && pml4 && cur->can_write_ && cur->node_ && cur->node_->write_ && nsnaps < 64)
        {
            snaps[nsnaps].vaddr_ = cur->vaddr_;
            snaps[nsnaps].aligned_len_ = cur->aligned_len_;
            snaps[nsnaps].file_len_ = cur->file_len_;
            snaps[nsnaps].offset_ = cur->offset_;
            snaps[nsnaps].node_ = cur->node_;
            __sync_add_and_fetch(&cur->node_->refcount_, 1);
            nsnaps++;
        }
        bool is_drop = is_clear_regions || (len != 0 && cur->vaddr_ >= q_start && (cur->vaddr_ + cur->aligned_len_) <= q_end);
        if (is_drop)
        {
            *pp = cur->next_;
            cur->next_ = dropped;
            dropped = cur;
            continue;
        }
        pp = &cur->next_;
    }
    spin_unlock_irqrestore(&mmap_shared_lock__, f);
    for (int i = 0; i < nsnaps; i++)
    {
        flush_shared_snap_range(&snaps[i], pml4, q_start, q_end);
        vfs__rel_node(snaps[i].node_);
    }
    while (dropped)
    {
        struct mmap_shared_region *nxt = dropped->next_;
        if (dropped->node_)
            vfs__rel_node(dropped->node_);
        mfree_kern(dropped);
        dropped = nxt;
    }
}
void mmap__release_shared_regions(struct task_vm *vm)
{
    mmap__flush_vm_range(vm, 0, 0, 0, true);
}
void mmap__clone_shared_regions(struct task_vm *dst_vm, struct task_vm *src_vm)
{
    if (!dst_vm || !src_vm)
        return;
    irq_flags_t f;
    spin_lock_irqsave(&mmap_shared_lock__, &f);
    struct mmap_shared_region *cur = src_vm->mmap_shared_;
    while (cur)
    {
        struct mmap_shared_region *cp = (struct mmap_shared_region *)malloc_kern(sizeof(struct mmap_shared_region));
        if (cp)
        {
            *cp = *cur;
            if (cp->node_)
                __sync_add_and_fetch(&cp->node_->refcount_, 1);
            cp->next_ = dst_vm->mmap_shared_;
            dst_vm->mmap_shared_ = cp;
        }
        cur = cur->next_;
    }
    spin_unlock_irqrestore(&mmap_shared_lock__, f);
}
#define PROT_NONE 0x0
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define PROT_EXEC 0x4
#define MAP_SHARED 0x01
#define MAP_PRIVATE 0x02
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FAILED ((void *)-1)
#define MMAP_MIN_ADDR 0x1000000000ULL
#define MMAP_MAX_ADDR 0x2000000000ULL
#define MMAP_MAX_LEN (256ULL * 1024ULL * 1024ULL)
// locked: caller must hold vm->vm_lock__ ->
static void vma__sync_high_locked(struct task_vm *vm)
{
    u64 hi = MMAP_MIN_ADDR;
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->end_ > hi)
            hi = cur->end_;
    }
    vm->mmap_end_ = hi;
    if (cur_task && cur_task->vm_ == vm)
        cur_task->mmap_end_ = hi;
}
// locked: caller must hold vm->vm_lock__ ->
static void vma__rm_range_locked(struct task_vm *vm, u64 start, u64 end)
{
    if (!vm || start >= end)
        return;
    struct vm_area **pp = &vm->vmas_;
    while (*pp)
    {
        struct vm_area *cur = *pp;
        if (cur->end_ <= start)
        {
            pp = &cur->next_;
            continue;
        }
        if (cur->start_ >= end)
            break;
        if (cur->start_ >= start && cur->end_ <= end)
        {
            *pp = cur->next_;
            mfree_kern(cur);
            continue;
        }
        if (cur->start_ < start && cur->end_ > end)
        {
            struct vm_area *right = (struct vm_area *)malloc_kern(sizeof(struct vm_area));
            if (right)
            {
                right->start_ = end;
                right->end_ = cur->end_;
                right->prot_ = cur->prot_;
                right->flags_ = cur->flags_;
                right->next_ = cur->next_;
                cur->end_ = start;
                cur->next_ = right;
                break;
            }
            cur->end_ = start;
            break;
        }
        if (cur->start_ < start)
        {
            cur->end_ = start;
            pp = &cur->next_;
        }
        else
        {
            cur->start_ = end;
            pp = &cur->next_;
        }
    }
    vma__sync_high_locked(vm);
}
// locked: caller must hold vm->vm_lock__ ->
static int vma__ins_locked(struct task_vm *vm, u64 start, u64 end, u32 prot, u32 flags)
{
    if (!vm || start >= end)
        return -err_inval;
    vma__rm_range_locked(vm, start, end);
    struct vm_area *node = (struct vm_area *)malloc_kern(sizeof(struct vm_area));
    if (!node)
        return -err_nomem;
    node->start_ = start;
    node->end_ = end;
    node->prot_ = prot;
    node->flags_ = flags;
    struct vm_area **pp = &vm->vmas_;
    while (*pp && (*pp)->start_ < start)
        pp = &(*pp)->next_;
    node->next_ = *pp;
    *pp = node;
    vma__sync_high_locked(vm);
    return 0;
}
// locked: caller must hold vm->vm_lock__ ->
static int vma__pick_va_locked(struct task_vm *vm, u64 aligned_len, u64 *out_va)
{
    if (!vm || aligned_len == 0 || aligned_len > (MMAP_MAX_ADDR - MMAP_MIN_ADDR))
        return -err_nomem;
    u64 cursor = MMAP_MIN_ADDR;
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->start_ > cursor && (cur->start_ - cursor) >= aligned_len)
        {
            *out_va = cursor;
            return 0;
        }
        if (cur->end_ > cursor)
            cursor = cur->end_;
    }
    if (cursor <= MMAP_MAX_ADDR && (MMAP_MAX_ADDR - cursor) >= aligned_len)
    {
        *out_va = cursor;
        return 0;
    }
    return -err_nomem;
}
int mmap__alloc_va_locked(struct task_vm *vm, u64 aligned_len, u32 prot, u32 flags, u64 *out_va)
{
    u64 va = 0;
    int rc = vma__pick_va_locked(vm, aligned_len, &va);
    if (rc != 0)
        return rc;
    rc = vma__ins_locked(vm, va, va + aligned_len, prot, flags);
    if (rc != 0)
        return rc;
    *out_va = va;
    return 0;
}
void mmap__remove_vma_locked(struct task_vm *vm, u64 start, u64 len)
{
    if (!vm || len == 0 || start > ~0ULL - len)
        return;
    vma__rm_range_locked(vm, start, start + len);
}
bool has_mmap_lazy_vma(struct task_vm *vm, u64 page_addr, u64 *out_vmm_flags, bool is_write, bool is_exec)
{
    if (!vm || page_addr < MMAP_MIN_ADDR || page_addr >= MMAP_MAX_ADDR)
        return false;
    irq_flags_t f;
    spin_lock_irqsave(&vm->vm_lock__, &f);
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->start_ > page_addr)
            break;
        if (page_addr < cur->end_)
        {
            if (!(cur->flags_ & VMA_FLAG_LAZY_ANON))
            {
                spin_unlock_irqrestore(&vm->vm_lock__, f);
                return false;
            }
            u32 prot = cur->prot_;
            spin_unlock_irqrestore(&vm->vm_lock__, f);
            if ((prot & (PROT_READ | PROT_WRITE | PROT_EXEC)) == 0)
                return false;
            if (is_write && !(prot & PROT_WRITE))
                return false;
            if (is_exec && !(prot & PROT_EXEC))
                return false;
            u64 flags = PAGE_PRESENT | PAGE_USER;
            if (prot & PROT_WRITE)
                flags |= PAGE_WRITE;
            if (!(prot & PROT_EXEC))
                flags |= PAGE_NX;
            if (out_vmm_flags)
                *out_vmm_flags = flags;
            return true;
        }
    }
    spin_unlock_irqrestore(&vm->vm_lock__, f);
    return false;
}
static bool is_vma_range_covered(struct task_vm *vm, u64 start, u64 end)
{
    if (!vm || start >= end || start < MMAP_MIN_ADDR || end > MMAP_MAX_ADDR)
        return false;
    irq_flags_t f;
    spin_lock_irqsave(&vm->vm_lock__, &f);
    u64 cursor = start;
    for (struct vm_area *cur = vm->vmas_; cur && cursor < end; cur = cur->next_)
    {
        if (cur->end_ <= cursor)
            continue;
        if (cur->start_ > cursor)
            break;
        cursor = (cur->end_ > end) ? end : cur->end_;
    }
    spin_unlock_irqrestore(&vm->vm_lock__, f);
    return cursor >= end;
}
static int vma__mprotect_range(struct task_vm *vm, u64 start, u64 end, u32 new_prot)
{
    if (!vm || start >= end)
        return 0;
    irq_flags_t f;
    spin_lock_irqsave(&vm->vm_lock__, &f);
    struct vm_area *cur = vm->vmas_;
    while (cur)
    {
        if (cur->end_ <= start)
        {
            cur = cur->next_;
            continue;
        }
        if (cur->start_ >= end)
            break;
        if (cur->start_ < start)
        {
            struct vm_area *right = (struct vm_area *)malloc_kern(sizeof(struct vm_area));
            if (!right)
            {
                spin_unlock_irqrestore(&vm->vm_lock__, f);
                return -err_nomem;
            }
            right->start_ = start;
            right->end_ = cur->end_;
            right->prot_ = cur->prot_;
            right->flags_ = cur->flags_;
            right->next_ = cur->next_;
            cur->end_ = start;
            cur->next_ = right;
            cur = right;
        }
        if (cur->end_ > end)
        {
            struct vm_area *tail = (struct vm_area *)malloc_kern(sizeof(struct vm_area));
            if (!tail)
            {
                spin_unlock_irqrestore(&vm->vm_lock__, f);
                return -err_nomem;
            }
            tail->start_ = end;
            tail->end_ = cur->end_;
            tail->prot_ = cur->prot_;
            tail->flags_ = cur->flags_;
            tail->next_ = cur->next_;
            cur->end_ = end;
            cur->next_ = tail;
        }
        cur->prot_ = new_prot;
        cur = cur->next_;
    }
    spin_unlock_irqrestore(&vm->vm_lock__, f);
    return 0;
}
void mmap__clone_vmas_locked(struct task_vm *dst_vm, struct task_vm *src_vm)
{
    if (!dst_vm || !src_vm)
        return;
    struct vm_area **tail = &dst_vm->vmas_;
    for (struct vm_area *cur = src_vm->vmas_; cur; cur = cur->next_)
    {
        struct vm_area *cp = (struct vm_area *)malloc_kern(sizeof(struct vm_area));
        if (!cp)
            break;
        *cp = *cur;
        cp->next_ = 0;
        *tail = cp;
        tail = &cp->next_;
    }
}
void mmap__release_vmas(struct task_vm *vm)
{
    if (!vm)
        return;
    irq_flags_t f;
    spin_lock_irqsave(&vm->vm_lock__, &f);
    struct vm_area *cur = vm->vmas_;
    vm->vmas_ = 0;
    spin_unlock_irqrestore(&vm->vm_lock__, f);
    while (cur)
    {
        struct vm_area *nxt = cur->next_;
        mfree_kern(cur);
        cur = nxt;
    }
}
u64 sys_mmap_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    const struct sys_mmap_args *user_args = (const struct sys_mmap_args *)arg1;
    struct sys_mmap_args kargs;
    if (!user_args || uaccess__from_user(&kargs, user_args, sizeof(kargs)) != 0)
        return (u64)MAP_FAILED;
    if (kargs.length_ == 0 || kargs.length_ > MMAP_MAX_LEN)
        return (u64)MAP_FAILED;
    if (!cur_task || !cur_task->cr3_)
        return (u64)MAP_FAILED;
    if ((kargs.prot_ & (PROT_WRITE | PROT_EXEC)) == (PROT_WRITE | PROT_EXEC))
        return (u64)MAP_FAILED;
    bool is_file_backed = !(kargs.flags_ & MAP_ANONYMOUS);
    bool is_lazy_anon = (!is_file_backed && !(kargs.flags_ & MAP_SHARED) && cur_task->vm_ != 0);
    struct vfs_node *file_node = 0;
    if (is_file_backed)
    {
        if (kargs.offset_ < 0 || kargs.fd_ < 0 || kargs.fd_ >= MAX_FD)
            return (u64)MAP_FAILED;
        file_node = vfs__get_fd(kargs.fd_);
        if (!file_node || (file_node->flags_ & 3U) == O_WRONLY ||
            (!file_node->read_ && !file_node->mmap_phys_))
        {
            if (file_node)
                vfs__rel_node(file_node);
            return (u64)MAP_FAILED;
        }
        if ((kargs.flags_ & MAP_SHARED) && (kargs.prot_ & PROT_WRITE) &&
            (file_node->flags_ & 3U) != O_RDWR)
        {
            vfs__rel_node(file_node);
            return (u64)MAP_FAILED;
        }
        if (file_node->mmap_phys_)
        {
            u64 aligned_map = (kargs.length_ + 4095ULL) & ~4095ULL;
            u64 max_map = ((u64)file_node->size_ + 4095ULL) & ~4095ULL;
            if (!(kargs.flags_ & MAP_SHARED) || (kargs.offset_ & 0xFFFLL) != 0 ||
                (u64)kargs.offset_ > max_map || aligned_map > max_map - (u64)kargs.offset_)
            {
                vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
        }
    }
    u64 vaddr = 0;
    u64 aligned_len = (kargs.length_ + 4095ULL) & ~4095ULL;
    u32 vma_flags = is_lazy_anon ? VMA_FLAG_LAZY_ANON : ((kargs.flags_ & MAP_SHARED) ? VMA_FLAG_SHARED : 0U);
    irq_flags_t vm_flags = 0;
    if (cur_task->vm_)
    {
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        if (kargs.flags_ & MAP_FIXED)
        {
            vaddr = (u64)kargs.addr_;
            if (vaddr < MMAP_MIN_ADDR || vaddr > MMAP_MAX_ADDR - aligned_len ||
                (vaddr & 0xFFFULL) != 0)
            {
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
            if (tin_mem__on_munmap(cur_task->vm_, vaddr, aligned_len) != 0)
            {
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
            if (vma__ins_locked(cur_task->vm_, vaddr, vaddr + aligned_len, (u32)kargs.prot_, vma_flags) != 0)
            {
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
        }
        else
        {
            if (mmap__alloc_va_locked(cur_task->vm_, aligned_len, (u32)kargs.prot_, vma_flags, &vaddr) != 0)
            {
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
        }
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
    }
    else
    {
        if (kargs.flags_ & MAP_FIXED)
        {
            vaddr = (u64)kargs.addr_;
            if (vaddr < MMAP_MIN_ADDR || vaddr > MMAP_MAX_ADDR - aligned_len ||
                (vaddr & 0xFFFULL) != 0)
            {
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
        }
        else
        {
            u64 cur_mmap = task__mmap_end(cur_task);
            if (cur_mmap < MMAP_MIN_ADDR)
                cur_mmap = MMAP_MIN_ADDR;
            vaddr = (cur_mmap + 4095ULL) & ~4095ULL;
            if (vaddr > MMAP_MAX_ADDR - aligned_len)
            {
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
            cur_task->mmap_end_ = vaddr + aligned_len;
        }
    }
    u64 num_pages = (kargs.length_ + 4095ULL) / 4096ULL;
    if (is_lazy_anon)
    {
        if (kargs.flags_ & MAP_FIXED)
        {
            mmap__flush_vm_range(cur_task->vm_, (u64 *)cur_task->cr3_, vaddr, aligned_len, false);
            vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, num_pages);
        }
        return vaddr;
    }
    bool allow_access = (kargs.prot_ & (PROT_READ | PROT_WRITE | PROT_EXEC)) != 0;
    u64 vmm_flags = PAGE_PRESENT | (allow_access ? PAGE_USER : PAGE_PROT_NONE);
    if (kargs.flags_ & MAP_SHARED)
        vmm_flags |= PAGE_SHARED;
    if (kargs.prot_ & PROT_WRITE)
        vmm_flags |= PAGE_WRITE;
    if (!(kargs.prot_ & PROT_EXEC))
        vmm_flags |= PAGE_NX;
    bool is_mmio_map = (is_file_backed && file_node && file_node->mmap_phys_);
    if (is_mmio_map)
        vmm_flags |= PAGE_MMIO | PAGE_PCD;
    if (kargs.flags_ & MAP_FIXED)
    {
        if (cur_task->vm_)
            mmap__flush_vm_range(cur_task->vm_, (u64 *)cur_task->cr3_, vaddr, aligned_len, false);
        vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, num_pages);
    }
    for (u64 i = 0; i < num_pages; i++)
    {
        u64 map_phys = 0;
        if (is_mmio_map)
        {
            map_phys = file_node->mmap_phys_(file_node, (u64)kargs.offset_ + i * 4096ULL);
            if (!map_phys)
            {
                vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, i);
                if (cur_task->vm_)
                {
                    spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                    vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len);
                    spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                }
                vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
        }
        else
        {
            void *phys = pmm__malloc_page();
            if (!phys)
            {
                term__print("mmap: out of physical memory\n");
                vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, i);
                if (cur_task->vm_)
                {
                    spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                    vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len);
                    spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                }
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
            if (is_file_backed)
            {
                u64 remaining = kargs.length_ - i * 4096ULL;
                u32 to_read = (remaining > 4096ULL) ? 4096U : (u32)remaining;
                int r = file_node->read_(file_node, (u64)kargs.offset_ + i * 4096ULL, to_read, (u8 *)phys);
                if (r < 0)
                {
                    pmm__mfree_page(phys);
                    vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, i);
                    if (cur_task->vm_)
                    {
                        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                        vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len);
                        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                    }
                    vfs__rel_node(file_node);
                    return (u64)MAP_FAILED;
                }
            }
            map_phys = (u64)phys;
        }
        if (!vmm__map_page((u64 *)cur_task->cr3_, vaddr + i * 4096ULL, map_phys, vmm_flags))
        {
            if (!is_mmio_map)
                pmm__mfree_page((void *)map_phys);
            vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, i);
            if (cur_task->vm_)
            {
                spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len);
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
            }
            if (file_node)
                vfs__rel_node(file_node);
            return (u64)MAP_FAILED;
        }
    }
    if (is_file_backed && (kargs.flags_ & MAP_SHARED) && file_node && cur_task->vm_)
    {
        bool can_wr = ((file_node->flags_ & 3U) == O_RDWR) && (is_mmio_map || file_node->write_ != 0);
        struct mmap_shared_region *reg = (struct mmap_shared_region *)malloc_kern(sizeof(struct mmap_shared_region));
        if (reg)
        {
            reg->vaddr_ = vaddr;
            reg->aligned_len_ = aligned_len;
            reg->file_len_ = kargs.length_;
            reg->offset_ = kargs.offset_;
            reg->can_write_ = can_wr;
            if (!is_mmio_map && can_wr)
            {
                reg->node_ = file_node;
                file_node = 0;
            }
            else
            {
                reg->node_ = 0;
            }
            irq_flags_t sf;
            spin_lock_irqsave(&mmap_shared_lock__, &sf);
            reg->next_ = cur_task->vm_->mmap_shared_;
            cur_task->vm_->mmap_shared_ = reg;
            spin_unlock_irqrestore(&mmap_shared_lock__, sf);
        }
    }
    if (file_node)
        vfs__rel_node(file_node);
    return vaddr;
}
u64 sys_munmap_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u64 addr = arg1;
    u64 length = arg2;
    if (length == 0 || length > MMAP_MAX_LEN)
        return (u64)-err_inval;
    if ((addr & 0xFFFULL) != 0)
        return (u64)-err_inval;
    if (addr < MMAP_MIN_ADDR || length > (MMAP_MAX_ADDR - addr))
        return (u64)-err_inval;
    if (!cur_task)
        return (u64)-err_perm;
    u64 num_pages = (length + 4095ULL) / 4096ULL;
    u64 aligned_len = num_pages * 4096ULL;
    if (cur_task->vm_)
    {
        mmap__flush_vm_range(cur_task->vm_, (u64 *)cur_task->cr3_, addr, aligned_len, false);
        irq_flags_t vm_flags = 0;
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        int mrc = tin_mem__on_munmap(cur_task->vm_, addr, aligned_len);
        if (mrc == 0)
            vma__rm_range_locked(cur_task->vm_, addr, addr + aligned_len);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        if (mrc != 0)
            return (u64)mrc;
    }
    vmm__unmap_range((u64 *)cur_task->cr3_, addr, num_pages);
    return 0;
}
u64 sys_msync_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u64 addr = arg1;
    u64 length = arg2;
    if ((addr & 0xFFFULL) != 0 || length > MMAP_MAX_LEN)
        return (u64)-err_inval;
    if (length > 0 && (addr < MMAP_MIN_ADDR || length > (MMAP_MAX_ADDR - addr)))
        return (u64)-err_inval;
    if (!cur_task || !cur_task->cr3_)
        return (u64)-err_inval;
    if (cur_task->vm_)
        mmap__flush_vm_range(cur_task->vm_, (u64 *)cur_task->cr3_, addr, length, false);
    vfs__sync();
    return 0;
}
u64 sys_mprotect_handler(u64 arg1, u64 arg2, u64 arg3)
{
    u64 addr = arg1;
    u64 length = arg2;
    int prot = (int)arg3;
    if ((addr & 0xFFFULL) != 0 || length == 0 || length > MMAP_MAX_LEN)
        return (u64)-err_inval;
    if ((prot & (PROT_WRITE | PROT_EXEC)) == (PROT_WRITE | PROT_EXEC))
        return (u64)-err_inval;
    if (addr < 0x400000000ULL || addr > 0x8000000000ULL ||
        length > (0x8000000000ULL - addr))
        return (u64)-err_nomem;
    if (!cur_task || !cur_task->cr3_)
        return (u64)-err_nomem;
    u64 num_pages = (length + 4095ULL) / 4096ULL;
    u64 span_bytes = num_pages * 4096ULL;
    if ((prot & PROT_WRITE) && cur_task->vm_)
    {
        bool is_denied = false;
        irq_flags_t sf;
        spin_lock_irqsave(&mmap_shared_lock__, &sf);
        struct mmap_shared_region *cur = cur_task->vm_->mmap_shared_;
        while (cur)
        {
            if (cur->vaddr_ < addr + span_bytes && (cur->vaddr_ + cur->aligned_len_) > addr && !cur->can_write_)
            {
                is_denied = true;
                break;
            }
            cur = cur->next_;
        }
        spin_unlock_irqrestore(&mmap_shared_lock__, sf);
        if (is_denied)
            return (u64)-err_acces;
    }
    irq_flags_t vm_flags = 0;
    if (cur_task->vm_)
    {
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        int check_rc = tin_mem__check_mprotect(cur_task->vm_, addr, span_bytes, (prot & PROT_WRITE) != 0, (prot & PROT_EXEC) != 0);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        if (check_rc != 0)
            return (u64)check_rc;
    }
    bool is_vma_covered = (cur_task->vm_ && is_vma_range_covered(cur_task->vm_, addr, addr + span_bytes));
    if (is_vma_covered)
    {
        int vrc = vma__mprotect_range(cur_task->vm_, addr, addr + span_bytes, (u32)prot);
        if (vrc != 0)
            return (u64)vrc;
    }
    bool allow_user = (prot & (PROT_READ | PROT_WRITE | PROT_EXEC)) != 0;
    int res = vmm__mprotect_pages_opt((u64 *)cur_task->cr3_, addr, num_pages, allow_user, (prot & PROT_WRITE) != 0, (prot & PROT_EXEC) != 0, is_vma_covered);
    if (res == 0 && cur_task->vm_)
    {
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        tin_mem__update_mprotect(cur_task->vm_, addr, span_bytes, (prot & PROT_WRITE) != 0, (prot & PROT_EXEC) != 0);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
    }
    return (u64)res;
}

// end