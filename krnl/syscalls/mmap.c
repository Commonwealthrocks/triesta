// mmap.c
// last updated: 26/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "core/lock.h"
#include "mm/pmm.h"
#include "mm/page_cache.h"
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
static void flush_shared_snap_range(const struct mmap_flush_snap *reg, u64 *pml4, u64 start, u64 end, bool is_force)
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
        u64 off_in_map = pg - reg->vaddr_;
        if (off_in_map >= reg->file_len_)
            continue;
        u64 file_off = (u64)reg->offset_ + off_in_map;
        if (file_off >= (u64)reg->node_->size_)
            continue;
        u64 paddr = vmm__pin_shared_dirty_page(pml4, pg, is_force);
        if (!paddr)
            continue;
        u64 rem = reg->file_len_ - off_in_map;
        u64 eof_rem = (u64)reg->node_->size_ - file_off;
        if (rem > eof_rem)
            rem = eof_rem;
        u32 chunk = (rem > 4096ULL) ? 4096U : (u32)rem;
        reg->node_->write_(reg->node_, file_off, chunk, (const u8 *)paddr);
        pmm__mfree_page((void *)paddr);
        has_written = true;
    }
    if (has_written && reg->node_->inode_)
    {
        elf__exec_cache_inval_ino(reg->node_->dev_, reg->node_->inode_);
        elf__dyn_cache_inval_ino(reg->node_->dev_, reg->node_->inode_);
    }
}
static int mmap__flush_vm_range_ex(struct task_vm *vm, u64 *pml4, u64 addr, u64 len, bool is_clear_regions, bool is_force, bool is_trim_regions)
{
    if (!vm)
        return 0;
    if (len != 0 && (addr > ~0ULL - len || addr + len > ~0ULL - 4095ULL))
        return -err_inval;
    u64 q_start = (len == 0) ? 0ULL : (addr & ~0xFFFULL);
    u64 q_end = (len == 0) ? 0ULL : ((addr + len + 4095ULL) & ~0xFFFULL);
    int skip = 0;
    for (;;)
    {
        struct mmap_flush_snap snaps[64];
        int nsnaps = 0;
        bool has_more = false;
        bool is_oom = false;
        struct mmap_shared_region *dropped = 0;
        irq_flags_t f;
        spin_lock_irqsave(&mmap_shared_lock__, &f);
        struct mmap_shared_region **pp = &vm->mmap_shared_;
        int seen = 0;
        while (*pp)
        {
            struct mmap_shared_region *cur = *pp;
            u64 cur_end = cur->vaddr_ + cur->aligned_len_;
            bool is_overlap = (len == 0) || (cur->vaddr_ < q_end && cur_end > q_start);
            if (!is_overlap)
            {
                pp = &cur->next_;
                continue;
            }
            if (!is_clear_regions && !is_trim_regions && seen < skip)
            {
                seen++;
                pp = &cur->next_;
                continue;
            }
            if (nsnaps >= 64)
            {
                has_more = true;
                break;
            }
            if (is_trim_regions && len != 0 && cur->vaddr_ < q_start && cur_end > q_end)
            {
                struct mmap_shared_region *right = (struct mmap_shared_region *)malloc_kern(sizeof(struct mmap_shared_region));
                if (!right)
                {
                    is_oom = true;
                    break;
                }
                if (pml4 && cur->can_write_ && cur->node_ && cur->node_->write_)
                {
                    snaps[nsnaps].vaddr_ = cur->vaddr_;
                    snaps[nsnaps].aligned_len_ = cur->aligned_len_;
                    snaps[nsnaps].file_len_ = cur->file_len_;
                    snaps[nsnaps].offset_ = cur->offset_;
                    snaps[nsnaps].node_ = cur->node_;
                    __sync_add_and_fetch(&cur->node_->refcount_, 1);
                    nsnaps++;
                }
                seen++;
                u64 left_span = q_start - cur->vaddr_;
                u64 right_delta = q_end - cur->vaddr_;
                right->vaddr_ = q_end;
                right->aligned_len_ = cur_end - q_end;
                right->file_len_ = (cur->file_len_ > right_delta) ? (cur->file_len_ - right_delta) : 0ULL;
                right->offset_ = cur->offset_ + (i64)right_delta;
                right->can_write_ = cur->can_write_;
                right->node_ = cur->node_;
                if (right->node_)
                    __sync_add_and_fetch(&right->node_->refcount_, 1);
                right->next_ = cur->next_;
                cur->next_ = right;
                cur->aligned_len_ = left_span;
                if (cur->file_len_ > left_span)
                    cur->file_len_ = left_span;
                pp = &cur->next_;
                continue;
            }
            if (pml4 && cur->can_write_ && cur->node_ && cur->node_->write_)
            {
                snaps[nsnaps].vaddr_ = cur->vaddr_;
                snaps[nsnaps].aligned_len_ = cur->aligned_len_;
                snaps[nsnaps].file_len_ = cur->file_len_;
                snaps[nsnaps].offset_ = cur->offset_;
                snaps[nsnaps].node_ = cur->node_;
                __sync_add_and_fetch(&cur->node_->refcount_, 1);
                nsnaps++;
            }
            seen++;
            if (is_clear_regions || (is_trim_regions && len != 0 && cur->vaddr_ >= q_start && cur_end <= q_end))
            {
                *pp = cur->next_;
                cur->next_ = dropped;
                dropped = cur;
                continue;
            }
            if (is_trim_regions && len != 0)
            {
                if (cur->vaddr_ < q_start)
                {
                    u64 left_span = q_start - cur->vaddr_;
                    cur->aligned_len_ = left_span;
                    if (cur->file_len_ > left_span)
                        cur->file_len_ = left_span;
                    pp = &cur->next_;
                    continue;
                }
                u64 delta = q_end - cur->vaddr_;
                cur->vaddr_ = q_end;
                cur->aligned_len_ = cur_end - q_end;
                cur->offset_ += (i64)delta;
                cur->file_len_ = (cur->file_len_ > delta) ? (cur->file_len_ - delta) : 0ULL;
            }
            pp = &cur->next_;
        }
        spin_unlock_irqrestore(&mmap_shared_lock__, f);
        for (int i = 0; i < nsnaps; i++)
        {
            flush_shared_snap_range(&snaps[i], pml4, q_start, q_end, is_force);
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
        if (is_oom)
            return -err_nomem;
        if (!has_more)
            break;
        if (!is_clear_regions && !is_trim_regions)
            skip += nsnaps;
    }
    return 0;
}
int mmap__flush_vm_range(struct task_vm *vm, u64 *pml4, u64 addr, u64 len, bool is_clear_regions)
{
    return mmap__flush_vm_range_ex(vm, pml4, addr, len, is_clear_regions, false, len != 0);
}
void mmap__release_shared_regions(struct task_vm *vm)
{
    (void)mmap__flush_vm_range(vm, 0, 0, 0, true);
}
int mmap__clone_shared_regions(struct task_vm *dst_vm, struct task_vm *src_vm)
{
    if (!dst_vm || !src_vm)
        return 0;
    struct mmap_shared_region *err_list = 0;
    irq_flags_t f;
    spin_lock_irqsave(&mmap_shared_lock__, &f);
    struct mmap_shared_region *cur = src_vm->mmap_shared_;
    while (cur)
    {
        struct mmap_shared_region *cp = (struct mmap_shared_region *)malloc_kern(sizeof(struct mmap_shared_region));
        if (!cp)
        {
            err_list = dst_vm->mmap_shared_;
            dst_vm->mmap_shared_ = 0;
            spin_unlock_irqrestore(&mmap_shared_lock__, f);
            while (err_list)
            {
                struct mmap_shared_region *nxt = err_list->next_;
                if (err_list->node_)
                    vfs__rel_node(err_list->node_);
                mfree_kern(err_list);
                err_list = nxt;
            }
            return -err_nomem;
        }
        *cp = *cur;
        if (cp->node_)
            __sync_add_and_fetch(&cp->node_->refcount_, 1);
        cp->next_ = dst_vm->mmap_shared_;
        dst_vm->mmap_shared_ = cp;
        cur = cur->next_;
    }
    spin_unlock_irqrestore(&mmap_shared_lock__, f);
    return 0;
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
#define MADV_NORMAL 0
#define MADV_RANDOM 1
#define MADV_SEQUENTIAL 2
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#define MADV_FREE 8
#define MREMAP_MAYMOVE 1
#define MREMAP_FIXED 2
#define MMAP_MIN_ADDR 0x1000000000ULL
#define MMAP_MAX_ADDR 0x2000000000ULL
#define MMAP_MAX_LEN (4096ULL * 1024ULL * 1024ULL)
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
static void vma__free_list(struct vm_area *head)
{
    while (head)
    {
        struct vm_area *nxt = head->next_;
        if (head->file_node_)
            vfs__rel_node(head->file_node_);
        mfree_kern(head);
        head = nxt;
    }
}
// locked: caller must hold vm->vm_lock__ ->
static int vma__rm_range_locked(struct task_vm *vm, u64 start, u64 end, struct vm_area **out_dropped)
{
    if (!vm || start >= end)
        return 0;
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
            if (out_dropped)
            {
                cur->next_ = *out_dropped;
                *out_dropped = cur;
            }
            else
            {
                if (cur->file_node_)
                    vfs__rel_node(cur->file_node_);
                mfree_kern(cur);
            }
            continue;
        }
        if (cur->start_ < start && cur->end_ > end)
        {
            struct vm_area *right = (struct vm_area *)malloc_kern(sizeof(struct vm_area));
            if (!right)
                return -err_nomem;
            u64 delta = end - cur->start_;
            u64 left_span = start - cur->start_;
            right->start_ = end;
            right->end_ = cur->end_;
            right->prot_ = cur->prot_;
            right->flags_ = cur->flags_;
            right->file_node_ = cur->file_node_;
            if (right->file_node_)
            {
                __sync_add_and_fetch(&right->file_node_->refcount_, 1);
                right->file_off_ = cur->file_off_ + delta;
                right->file_len_ = (cur->file_len_ > delta) ? (cur->file_len_ - delta) : 0ULL;
                if (cur->file_len_ > left_span)
                    cur->file_len_ = left_span;
            }
            else
            {
                right->file_off_ = 0;
                right->file_len_ = 0;
            }
            right->next_ = cur->next_;
            cur->end_ = start;
            cur->next_ = right;
            break;
        }
        if (cur->start_ < start)
        {
            u64 left_span = start - cur->start_;
            cur->end_ = start;
            if (cur->file_node_ && cur->file_len_ > left_span)
                cur->file_len_ = left_span;
            pp = &cur->next_;
        }
        else
        {
            u64 delta = end - cur->start_;
            cur->start_ = end;
            if (cur->file_node_)
            {
                cur->file_off_ += delta;
                cur->file_len_ = (cur->file_len_ > delta) ? (cur->file_len_ - delta) : 0ULL;
            }
            pp = &cur->next_;
        }
    }
    vma__sync_high_locked(vm);
    return 0;
}
// locked: caller must hold vm->vm_lock__ ->
static int vma__ins_file_locked(struct task_vm *vm, u64 start, u64 end, u32 prot, u32 flags, struct vfs_node *file_node, u64 file_off, u64 file_len, struct vm_area **out_dropped)
{
    if (!vm || start >= end)
        return -err_inval;
    struct vm_area *node = (struct vm_area *)malloc_kern(sizeof(struct vm_area));
    if (!node)
        return -err_nomem;
    int rm_rc = vma__rm_range_locked(vm, start, end, out_dropped);
    if (rm_rc != 0)
    {
        mfree_kern(node);
        return rm_rc;
    }
    node->start_ = start;
    node->end_ = end;
    node->prot_ = prot;
    node->flags_ = flags;
    node->file_node_ = file_node;
    node->file_off_ = file_off;
    node->file_len_ = file_len;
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
    rc = vma__ins_file_locked(vm, va, va + aligned_len, prot, flags, 0, 0, 0, 0);
    if (rc != 0)
        return rc;
    *out_va = va;
    return 0;
}
void mmap__remove_vma_locked(struct task_vm *vm, u64 start, u64 len)
{
    if (!vm || len == 0 || start > ~0ULL - len)
        return;
    vma__rm_range_locked(vm, start, start + len, 0);
}
bool mmap__try_fault_vma(struct task_vm *vm, u64 *pml4, u64 fault_addr, bool is_write, bool is_exec)
{
    if (!vm || !pml4)
        return false;
    u64 page_addr = fault_addr & ~0xFFFULL;
    if (page_addr < MMAP_MIN_ADDR || page_addr >= MMAP_MAX_ADDR)
        return false;
    u32 flags_vma = 0;
    u32 prot = 0;
    struct vfs_node *fnode = 0;
    u64 read_off = 0;
    u32 to_read = 0;
    irq_flags_t f;
    spin_lock_irqsave(&vm->vm_lock__, &f);
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->start_ > page_addr)
            break;
        if (page_addr < cur->end_)
        {
            flags_vma = cur->flags_;
            prot = cur->prot_;
            if (flags_vma & VMA_FLAG_LAZY_FILE)
            {
                fnode = cur->file_node_;
                if (fnode && fnode->read_)
                {
                    u64 off_in_vma = page_addr - cur->start_;
                    read_off = cur->file_off_ + off_in_vma;
                    if (off_in_vma < cur->file_len_)
                    {
                        u64 rem = cur->file_len_ - off_in_vma;
                        to_read = (rem > 4096ULL) ? 4096U : (u32)rem;
                    }
                    __sync_add_and_fetch(&fnode->refcount_, 1);
                }
                else
                {
                    fnode = 0;
                }
            }
            break;
        }
    }
    spin_unlock_irqrestore(&vm->vm_lock__, f);
    if (!(flags_vma & (VMA_FLAG_LAZY_ANON | VMA_FLAG_LAZY_FILE)))
        return false;
    if ((prot & (PROT_READ | PROT_WRITE | PROT_EXEC)) == 0 || (is_write && !(prot & PROT_WRITE)) || (is_exec && !(prot & PROT_EXEC)))
    {
        if (fnode)
            vfs__rel_node(fnode);
        return false;
    }
    if (flags_vma & VMA_FLAG_LAZY_ANON)
    {
        void *phys = pmm__malloc_page();
        if (!phys)
            return false;
        bool is_mapped = false;
        bool is_phys_owned = true;
        spin_lock_irqsave(&vm->vm_lock__, &f);
        for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
        {
            if (cur->start_ > page_addr)
                break;
            if (page_addr < cur->end_)
            {
                if ((cur->flags_ & VMA_FLAG_LAZY_ANON) && (cur->prot_ & (PROT_READ | PROT_WRITE | PROT_EXEC)) != 0 && (!is_write || (cur->prot_ & PROT_WRITE)) && (!is_exec || (cur->prot_ & PROT_EXEC)))
                {
                    u64 vmm_flags = PAGE_PRESENT | PAGE_USER;
                    if (cur->prot_ & PROT_WRITE)
                        vmm_flags |= PAGE_WRITE;
                    if (!(cur->prot_ & PROT_EXEC))
                        vmm_flags |= PAGE_NX;
                    is_mapped = vmm__try_map_fault_page(pml4, page_addr, (u64)phys, vmm_flags);
                    is_phys_owned = false;
                }
                break;
            }
        }
        spin_unlock_irqrestore(&vm->vm_lock__, f);
        if (is_phys_owned)
            pmm__mfree_page(phys);
        return is_mapped;
    }
    if (!fnode)
        return false;
    void *phys = pmm__malloc_page_raw();
    if (!phys)
    {
        vfs__rel_node(fnode);
        return false;
    }
    if (to_read > 0)
    {
        int r = fnode->read_(fnode, read_off, to_read, (u8 *)phys);
        if (r < 0)
        {
            pmm__mfree_page(phys);
            vfs__rel_node(fnode);
            return false;
        }
        if (fnode->inode_ && r > 0)
            page_cache__sync_read(fnode->dev_, fnode->inode_, read_off, (u32)r, (u8 *)phys);
        if ((u32)r < 4096U)
            memset((u8 *)phys + (u32)r, 0, 4096U - (u32)r);
    }
    else
    {
        memset(phys, 0, 4096U);
    }
    bool is_mapped = false;
    bool is_phys_owned = true;
    spin_lock_irqsave(&vm->vm_lock__, &f);
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->start_ > page_addr)
            break;
        if (page_addr < cur->end_)
        {
            if ((cur->flags_ & VMA_FLAG_LAZY_FILE) && cur->file_node_ == fnode && (cur->file_off_ + (page_addr - cur->start_)) == read_off && (cur->prot_ & (PROT_READ | PROT_WRITE | PROT_EXEC)) != 0 && (!is_write || (cur->prot_ & PROT_WRITE)) && (!is_exec || (cur->prot_ & PROT_EXEC)))
            {
                u64 vmm_flags = PAGE_PRESENT | PAGE_USER;
                if (cur->prot_ & PROT_WRITE)
                    vmm_flags |= PAGE_WRITE;
                if (!(cur->prot_ & PROT_EXEC))
                    vmm_flags |= PAGE_NX;
                is_mapped = vmm__try_map_fault_page(pml4, page_addr, (u64)phys, vmm_flags);
                is_phys_owned = false;
            }
            break;
        }
    }
    spin_unlock_irqrestore(&vm->vm_lock__, f);
    if (is_phys_owned)
        pmm__mfree_page(phys);
    vfs__rel_node(fnode);
    return is_mapped;
}
static bool is_vma_range_noexec(struct task_vm *vm, u64 start, u64 end)
{
    if (!vm || start >= end)
        return false;
    bool is_nx = false;
    irq_flags_t f;
    spin_lock_irqsave(&vm->vm_lock__, &f);
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->end_ <= start)
            continue;
        if (cur->start_ >= end)
            break;
        if (cur->flags_ & VMA_FLAG_NOEXEC)
        {
            is_nx = true;
            break;
        }
    }
    spin_unlock_irqrestore(&vm->vm_lock__, f);
    return is_nx;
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
    if (new_prot & PROT_EXEC)
    {
        for (struct vm_area *chk = vm->vmas_; chk; chk = chk->next_)
        {
            if (chk->end_ <= start)
                continue;
            if (chk->start_ >= end)
                break;
            if (chk->flags_ & VMA_FLAG_NOEXEC)
            {
                spin_unlock_irqrestore(&vm->vm_lock__, f);
                return -err_acces;
            }
        }
    }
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
            u64 delta = start - cur->start_;
            right->start_ = start;
            right->end_ = cur->end_;
            right->prot_ = cur->prot_;
            right->flags_ = cur->flags_;
            right->file_node_ = cur->file_node_;
            if (right->file_node_)
            {
                __sync_add_and_fetch(&right->file_node_->refcount_, 1);
                right->file_off_ = cur->file_off_ + delta;
                right->file_len_ = (cur->file_len_ > delta) ? (cur->file_len_ - delta) : 0ULL;
                if (cur->file_len_ > delta)
                    cur->file_len_ = delta;
            }
            else
            {
                right->file_off_ = 0;
                right->file_len_ = 0;
            }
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
            u64 delta = end - cur->start_;
            tail->start_ = end;
            tail->end_ = cur->end_;
            tail->prot_ = cur->prot_;
            tail->flags_ = cur->flags_;
            tail->file_node_ = cur->file_node_;
            if (tail->file_node_)
            {
                __sync_add_and_fetch(&tail->file_node_->refcount_, 1);
                tail->file_off_ = cur->file_off_ + delta;
                tail->file_len_ = (cur->file_len_ > delta) ? (cur->file_len_ - delta) : 0ULL;
                if (cur->file_len_ > delta)
                    cur->file_len_ = delta;
            }
            else
            {
                tail->file_off_ = 0;
                tail->file_len_ = 0;
            }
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
int mmap__clone_vmas_locked(struct task_vm *dst_vm, struct task_vm *src_vm)
{
    if (!dst_vm || !src_vm)
        return 0;
    struct vm_area **tail = &dst_vm->vmas_;
    for (struct vm_area *cur = src_vm->vmas_; cur; cur = cur->next_)
    {
        struct vm_area *cp = (struct vm_area *)malloc_kern(sizeof(struct vm_area));
        if (!cp)
        {
            vma__free_list(dst_vm->vmas_);
            dst_vm->vmas_ = 0;
            return -err_nomem;
        }
        *cp = *cur;
        if (cp->file_node_)
            __sync_add_and_fetch(&cp->file_node_->refcount_, 1);
        cp->next_ = 0;
        *tail = cp;
        tail = &cp->next_;
    }
    return 0;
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
    vma__free_list(cur);
}
u64 sys_mmap_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    const struct sys_mmap_args *user_args = (const struct sys_mmap_args *)arg1;
    struct sys_mmap_args kargs;
    if (!user_args || uaccess__from_user(&kargs, user_args, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (kargs.length_ == 0 || kargs.length_ > MMAP_MAX_LEN)
        return (u64)-err_inval;
    if (!cur_task || !cur_task->cr3_)
        return (u64)-err_perm;
    if ((kargs.prot_ & ~(PROT_READ | PROT_WRITE | PROT_EXEC)) != 0)
        return (u64)-err_inval;
    if ((kargs.prot_ & (PROT_WRITE | PROT_EXEC)) == (PROT_WRITE | PROT_EXEC))
        return (u64)-err_inval;
    bool is_priv = (kargs.flags_ & MAP_PRIVATE) != 0;
    bool is_shr = (kargs.flags_ & MAP_SHARED) != 0;
    if (is_priv == is_shr)
        return (u64)-err_inval;
    bool is_file_backed = !(kargs.flags_ & MAP_ANONYMOUS);
    bool is_lazy_anon = (!is_file_backed && !(kargs.flags_ & MAP_SHARED) && cur_task->vm_ != 0);
    struct vfs_node *file_node = 0;
    bool is_noexec_file = false;
    if (is_file_backed)
    {
        u64 file_aligned_len = (kargs.length_ + 4095ULL) & ~4095ULL;
        if (kargs.offset_ < 0 || (kargs.offset_ & 0xFFFLL) != 0 || (u64)kargs.offset_ > 0x7FFFFFFFFFFFFFFFULL - file_aligned_len)
            return (u64)-err_inval;
        if (kargs.fd_ < 0 || kargs.fd_ >= MAX_FD)
            return (u64)-err_badf;
        file_node = vfs__get_fd(kargs.fd_);
        if (!file_node)
            return (u64)-err_badf;
        if ((file_node->flags_ & 3U) == O_WRONLY || (!file_node->read_ && !file_node->mmap_phys_))
        {
            vfs__rel_node(file_node);
            return (u64)-err_acces;
        }
        if ((kargs.flags_ & MAP_SHARED) && (kargs.prot_ & PROT_WRITE) &&
            (file_node->flags_ & 3U) != O_RDWR)
        {
            vfs__rel_node(file_node);
            return (u64)-err_acces;
        }
        if (file_node->mount_ && (file_node->mount_->flags_ & MNT_NOEXEC))
        {
            is_noexec_file = true;
            if (kargs.prot_ & PROT_EXEC)
            {
                vfs__rel_node(file_node);
                return (u64)-err_acces;
            }
        }
        if (file_node->mmap_phys_)
        {
            u64 aligned_map = (kargs.length_ + 4095ULL) & ~4095ULL;
            u64 max_map = ((u64)file_node->size_ + 4095ULL) & ~4095ULL;
            if (!(kargs.flags_ & MAP_SHARED) || (u64)kargs.offset_ > max_map || aligned_map > max_map - (u64)kargs.offset_)
            {
                vfs__rel_node(file_node);
                return (u64)-err_inval;
            }
        }
    }
    bool is_lazy_file = (is_file_backed && !(kargs.flags_ & MAP_SHARED) && cur_task->vm_ != 0 && file_node && (file_node->mode_ & 0170000U) == 0100000U && file_node->read_ != 0 && !file_node->mmap_phys_ && !file_node->is_pty_ && !file_node->is_socket_);
    u64 vaddr = 0;
    u64 aligned_len = (kargs.length_ + 4095ULL) & ~4095ULL;
    u32 vma_flags = is_lazy_anon ? VMA_FLAG_LAZY_ANON : (is_lazy_file ? VMA_FLAG_LAZY_FILE : ((kargs.flags_ & MAP_SHARED) ? VMA_FLAG_SHARED : 0U));
    if (is_noexec_file)
        vma_flags |= VMA_FLAG_NOEXEC;
    struct vm_area *dropped = 0;
    irq_flags_t vm_flags = 0;
    u64 num_pages = (kargs.length_ + 4095ULL) / 4096ULL;
    bool has_pre_unmapped = false;
    if (cur_task->vm_)
    {
        if (kargs.flags_ & MAP_FIXED)
        {
            vaddr = (u64)kargs.addr_;
            if (vaddr < MMAP_MIN_ADDR || vaddr > MMAP_MAX_ADDR - aligned_len || (vaddr & 0xFFFULL) != 0)
            {
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)-err_inval;
            }
            // flush shared regions and remove vmas before unmapping ptes
            int fl_rc = mmap__flush_vm_range(cur_task->vm_, (u64 *)cur_task->cr3_, vaddr, aligned_len, false);
            if (fl_rc != 0)
            {
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)fl_rc;
            }
            spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
            int pre_rm = vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len, &dropped);
            spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
            if (dropped)
            {
                vma__free_list(dropped);
                dropped = 0;
            }
            if (pre_rm != 0)
            {
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)pre_rm;
            }
            vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, num_pages);
            spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
            int tin_rc = tin_mem__on_munmap(cur_task->vm_, vaddr, aligned_len);
            spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
            if (tin_rc != 0)
            {
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)tin_rc;
            }
            has_pre_unmapped = true;
            spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
            if (vma__ins_file_locked(cur_task->vm_, vaddr, vaddr + aligned_len, (u32)kargs.prot_, vma_flags, is_lazy_file ? file_node : 0, is_lazy_file ? (u64)kargs.offset_ : 0ULL, is_lazy_file ? kargs.length_ : 0ULL, &dropped) != 0)
            {
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)-err_nomem;
            }
        }
        else
        {
            spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
            if (vma__pick_va_locked(cur_task->vm_, aligned_len, &vaddr) != 0 || vma__ins_file_locked(cur_task->vm_, vaddr, vaddr + aligned_len, (u32)kargs.prot_, vma_flags, is_lazy_file ? file_node : 0, is_lazy_file ? (u64)kargs.offset_ : 0ULL, is_lazy_file ? kargs.length_ : 0ULL, &dropped) != 0)
            {
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)-err_nomem;
            }
        }
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        if (dropped)
            vma__free_list(dropped);
    }
    else
    {
        if (kargs.flags_ & MAP_FIXED)
        {
            vaddr = (u64)kargs.addr_;
            if (vaddr < MMAP_MIN_ADDR || vaddr > MMAP_MAX_ADDR - aligned_len || (vaddr & 0xFFFULL) != 0)
            {
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)-err_inval;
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
                return (u64)-err_nomem;
            }
            cur_task->mmap_end_ = vaddr + aligned_len;
        }
    }
    if (is_lazy_anon || is_lazy_file)
    {
        if ((kargs.flags_ & MAP_FIXED) && !has_pre_unmapped)
            vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, num_pages);
        return vaddr;
    }
    bool allow_access = (kargs.prot_ & (PROT_READ | PROT_WRITE | PROT_EXEC)) != 0;
    u64 vmm_flags = allow_access ? (PAGE_PRESENT | PAGE_USER) : PAGE_PROT_NONE;
    if (kargs.flags_ & MAP_SHARED)
        vmm_flags |= PAGE_SHARED;
    if (kargs.prot_ & PROT_WRITE)
        vmm_flags |= PAGE_WRITE;
    if (!(kargs.prot_ & PROT_EXEC))
        vmm_flags |= PAGE_NX;
    bool is_mmio_map = (is_file_backed && file_node && file_node->mmap_phys_);
    if (is_mmio_map)
        vmm_flags |= PAGE_MMIO | PAGE_PCD;
    if ((kargs.flags_ & MAP_FIXED) && !has_pre_unmapped)
        vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, num_pages);
    bool is_cached_shared = (is_file_backed && (kargs.flags_ & MAP_SHARED) && !is_mmio_map && file_node && file_node->inode_ != 0 && (kargs.offset_ & 0xFFFLL) == 0);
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
                    struct vm_area *err_drop = 0;
                    spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                    vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len, &err_drop);
                    spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                    vma__free_list(err_drop);
                }
                vfs__rel_node(file_node);
                return (u64)-err_io;
            }
        }
        else if (is_cached_shared)
        {
            u64 pg_idx = ((u64)kargs.offset_ >> 12) + i;
            map_phys = page_cache__acquire(file_node, pg_idx, 4096U);
            if (!map_phys)
            {
                vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, i);
                if (cur_task->vm_)
                {
                    struct vm_area *err_drop = 0;
                    spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                    vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len, &err_drop);
                    spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                    vma__free_list(err_drop);
                }
                vfs__rel_node(file_node);
                return (u64)-err_nomem;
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
                    struct vm_area *err_drop = 0;
                    spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                    vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len, &err_drop);
                    spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                    vma__free_list(err_drop);
                }
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)-err_nomem;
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
                        struct vm_area *err_drop = 0;
                        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                        vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len, &err_drop);
                        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                        vma__free_list(err_drop);
                    }
                    vfs__rel_node(file_node);
                    return (u64)-err_io;
                }
                if (file_node->inode_ && r > 0)
                    page_cache__sync_read(file_node->dev_, file_node->inode_, (u64)kargs.offset_ + i * 4096ULL, (u32)r, (u8 *)phys);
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
                struct vm_area *err_drop = 0;
                spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len, &err_drop);
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                vma__free_list(err_drop);
            }
            if (file_node)
                vfs__rel_node(file_node);
            return (u64)-err_nomem;
        }
    }
    if (is_file_backed && (kargs.flags_ & MAP_SHARED) && file_node && cur_task->vm_)
    {
        bool can_wr = ((file_node->flags_ & 3U) == O_RDWR) && (is_mmio_map || file_node->write_ != 0);
        struct mmap_shared_region *reg = (struct mmap_shared_region *)malloc_kern(sizeof(struct mmap_shared_region));
        if (!reg)
        {
            vmm__unmap_range((u64 *)cur_task->cr3_, vaddr, num_pages);
            struct vm_area *err_drop = 0;
            spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
            vma__rm_range_locked(cur_task->vm_, vaddr, vaddr + aligned_len, &err_drop);
            spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
            vma__free_list(err_drop);
            vfs__rel_node(file_node);
            return (u64)-err_nomem;
        }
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
    if (addr < MMAP_MIN_ADDR || addr >= MMAP_MAX_ADDR || length > (MMAP_MAX_ADDR - addr))
        return (u64)-err_inval;
    if (!cur_task)
        return (u64)-err_perm;
    u64 num_pages = (length + 4095ULL) / 4096ULL;
    u64 aligned_len = num_pages * 4096ULL;
    if (cur_task->vm_)
    {
        int fl_rc = mmap__flush_vm_range(cur_task->vm_, (u64 *)cur_task->cr3_, addr, aligned_len, false);
        if (fl_rc != 0)
            return (u64)fl_rc;
        irq_flags_t vm_flags = 0;
        struct vm_area *dropped = 0;
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        int rm_rc = vma__rm_range_locked(cur_task->vm_, addr, addr + aligned_len, &dropped);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        if (dropped)
            vma__free_list(dropped);
        if (rm_rc != 0)
            return (u64)rm_rc;
        vmm__unmap_range((u64 *)cur_task->cr3_, addr, num_pages);
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        int mrc = tin_mem__on_munmap(cur_task->vm_, addr, aligned_len);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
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
    if (length > 0 && (addr < MMAP_MIN_ADDR || addr >= MMAP_MAX_ADDR || length > (MMAP_MAX_ADDR - addr)))
        return (u64)-err_inval;
    if (!cur_task || !cur_task->cr3_)
        return (u64)-err_inval;
    if (cur_task->vm_)
        mmap__flush_vm_range_ex(cur_task->vm_, (u64 *)cur_task->cr3_, addr, length, false, true, false);
    vfs__sync();
    return 0;
}
u64 sys_mprotect_handler(u64 arg1, u64 arg2, u64 arg3)
{
    u64 addr = arg1;
    u64 length = arg2;
    int prot = (int)arg3;
    if ((addr & 0xFFFULL) != 0 || length > MMAP_MAX_LEN)
        return (u64)-err_inval;
    if ((prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC)) != 0)
        return (u64)-err_inval;
    if ((prot & (PROT_WRITE | PROT_EXEC)) == (PROT_WRITE | PROT_EXEC))
        return (u64)-err_inval;
    if (length == 0)
        return (addr < 0x400000000ULL || addr >= 0x8000000000ULL) ? (u64)-err_nomem : 0;
    if (addr < 0x400000000ULL || addr >= 0x8000000000ULL || length > (0x8000000000ULL - addr))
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
    if ((prot & PROT_EXEC) && cur_task->vm_ && is_vma_range_noexec(cur_task->vm_, addr, addr + span_bytes))
        return (u64)-err_acces;
    irq_flags_t vm_flags = 0;
    u32 tin_prev_prot = 0;
    bool has_tin_reg = false;
    bool allow_write = (prot & PROT_WRITE) != 0;
    bool allow_exec = (prot & PROT_EXEC) != 0;
    if (cur_task->vm_)
    {
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        int check_rc = tin_mem__begin_mprotect(cur_task->vm_, addr, span_bytes, allow_write, allow_exec, &tin_prev_prot, &has_tin_reg);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        if (check_rc != 0)
            return (u64)check_rc;
    }
    bool is_vma_covered = (cur_task->vm_ && is_vma_range_covered(cur_task->vm_, addr, addr + span_bytes));
    if (is_vma_covered)
    {
        int vrc = vma__mprotect_range(cur_task->vm_, addr, addr + span_bytes, (u32)prot);
        if (vrc != 0)
        {
            if (has_tin_reg)
            {
                spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                tin_mem__finish_mprotect(cur_task->vm_, addr, span_bytes, tin_prev_prot, allow_write, false);
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
            }
            return (u64)vrc;
        }
    }
    bool allow_user = (prot & (PROT_READ | PROT_WRITE | PROT_EXEC)) != 0;
    int res = vmm__mprotect_pages_opt((u64 *)cur_task->cr3_, addr, num_pages, allow_user, allow_write, allow_exec, is_vma_covered);
    if (has_tin_reg)
    {
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        tin_mem__finish_mprotect(cur_task->vm_, addr, span_bytes, tin_prev_prot, allow_write, res == 0);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
    }
    return (u64)res;
}
// locked: caller must hold vm->vm_lock__ ->
static struct vm_area *vma__lookup_covering_locked(struct task_vm *vm, u64 start, u64 end)
{
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->start_ > start)
            break;
        if (cur->start_ <= start && cur->end_ >= end)
            return cur;
    }
    return 0;
}
// locked: caller must hold vm->vm_lock__ ->
static bool is_vma_range_free_locked(struct task_vm *vm, u64 start, u64 end)
{
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->end_ <= start)
            continue;
        if (cur->start_ >= end)
            break;
        return false;
    }
    return true;
}
// locked: caller must hold vm->vm_lock__ ->
static bool is_vma_range_tin_locked(struct task_vm *vm, u64 start, u64 end)
{
    for (struct vm_area *cur = vm->vmas_; cur; cur = cur->next_)
    {
        if (cur->end_ <= start)
            continue;
        if (cur->start_ >= end)
            break;
        if (cur->flags_ & VMA_FLAG_TIN)
            return true;
    }
    return false;
}
static bool is_mmap_map_zero_tail(u64 *pml4, u64 base_va, u64 num_pages, u32 prot, u32 vflags)
{
    bool allow_access = (prot & (PROT_READ | PROT_WRITE | PROT_EXEC)) != 0;
    u64 vmm_flags = allow_access ? (PAGE_PRESENT | PAGE_USER) : PAGE_PROT_NONE;
    if (vflags & VMA_FLAG_SHARED)
        vmm_flags |= PAGE_SHARED;
    if (prot & PROT_WRITE)
        vmm_flags |= PAGE_WRITE;
    if (!(prot & PROT_EXEC))
        vmm_flags |= PAGE_NX;
    for (u64 i = 0; i < num_pages; i++)
    {
        void *phys = pmm__malloc_page();
        if (!phys)
        {
            vmm__unmap_range(pml4, base_va, i);
            return false;
        }
        if (!vmm__map_page(pml4, base_va + i * 4096ULL, (u64)phys, vmm_flags))
        {
            pmm__mfree_page(phys);
            vmm__unmap_range(pml4, base_va, i);
            return false;
        }
    }
    return true;
}
u64 sys_madvise_handler(u64 arg1, u64 arg2, u64 arg3)
{
    u64 addr = arg1;
    u64 length = arg2;
    int advice = (int)arg3;
    if ((addr & 0xFFFULL) != 0 || length > MMAP_MAX_LEN)
        return (u64)-err_inval;
    if (advice != MADV_NORMAL && advice != MADV_RANDOM &&
        advice != MADV_SEQUENTIAL && advice != MADV_WILLNEED &&
        advice != MADV_DONTNEED && advice != MADV_FREE)
        return (u64)-err_inval;
    if (length == 0)
        return (addr < 0x400000000ULL || addr >= 0x8000000000ULL) ? (u64)-err_nomem : 0;
    if (addr < 0x400000000ULL || addr >= 0x8000000000ULL || length > (0x8000000000ULL - addr))
        return (u64)-err_nomem;
    if (!cur_task || !cur_task->cr3_)
        return (u64)-err_nomem;
    u64 num_pages = (length + 4095ULL) / 4096ULL;
    u64 end = addr + num_pages * 4096ULL;
    u64 cur_heap = task__heap_end(cur_task);
    bool is_heap_rng = (cur_heap > 0x800000000ULL && addr >= 0x800000000ULL && end <= cur_heap);
    if (advice == MADV_NORMAL || advice == MADV_RANDOM || advice == MADV_SEQUENTIAL)
        return 0;
    if (advice == MADV_DONTNEED || advice == MADV_FREE)
    {
        if (is_heap_rng)
        {
            vmm__unmap_range((u64 *)cur_task->cr3_, addr, num_pages);
            return 0;
        }
        if (!cur_task->vm_ || addr < MMAP_MIN_ADDR || end > MMAP_MAX_ADDR)
            return 0;
        u64 starts[64];
        u64 ends[64];
        u64 cursor = addr;
        for (;;)
        {
            int cnt = 0;
            bool is_tin = false;
            u64 next_cursor = end;
            irq_flags_t vf;
            spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vf);
            for (struct vm_area *v = cur_task->vm_->vmas_; v && cursor < end; v = v->next_)
            {
                if (v->end_ <= cursor)
                    continue;
                if (v->start_ >= end)
                    break;
                if (v->flags_ & VMA_FLAG_TIN)
                {
                    is_tin = true;
                    break;
                }
                u64 s = (v->start_ > cursor) ? v->start_ : cursor;
                u64 e = (v->end_ < end) ? v->end_ : end;
                if ((v->flags_ & (VMA_FLAG_LAZY_ANON | VMA_FLAG_LAZY_FILE)) != 0 &&
                    (v->flags_ & VMA_FLAG_SHARED) == 0 && e > s)
                {
                    if (cnt >= 64)
                    {
                        next_cursor = s;
                        break;
                    }
                    starts[cnt] = s;
                    ends[cnt] = e;
                    cnt++;
                }
                cursor = e;
            }
            spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vf);
            if (is_tin)
                return (u64)-err_inval;
            for (int i = 0; i < cnt; i++)
                vmm__unmap_range((u64 *)cur_task->cr3_, starts[i], (ends[i] - starts[i]) / 4096ULL);
            if (next_cursor >= end)
                break;
            cursor = next_cursor;
        }
        return 0;
    }
    if (advice == MADV_WILLNEED)
    {
        u64 low_wm = pmm__fetch_low_watermark();
        if (pmm__fetch_free_pages() <= low_wm)
            return 0;
        u64 max_pf = (num_pages > 64ULL) ? 64ULL : num_pages;
        for (u64 i = 0; i < max_pf; i++)
        {
            if (pmm__fetch_free_pages() <= low_wm)
                break;
            u64 pg = addr + i * 4096ULL;
            if (vmm__fetch_pte((u64 *)cur_task->cr3_, pg))
                continue;
            if (is_heap_rng)
                (void)vmm__alloc_demand_page((u64 *)cur_task->cr3_, pg);
            else if (cur_task->vm_ && pg >= MMAP_MIN_ADDR && pg < MMAP_MAX_ADDR)
                (void)mmap__try_fault_vma(cur_task->vm_, (u64 *)cur_task->cr3_, pg, false, false);
        }
        return 0;
    }
    return 0;
}
u64 sys_mremap_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task || !cur_task->vm_ || !cur_task->cr3_)
        return (u64)-err_perm;
    struct sys_mremap_args kargs;
    if (uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    u64 old_addr = (u64)kargs.old_addr_;
    u64 old_size = kargs.old_size_;
    u64 new_size = kargs.new_size_;
    int flags = kargs.flags_;
    u64 new_addr_req = (u64)kargs.new_addr_;
    if ((old_addr & 0xFFFULL) != 0 || old_size == 0 || new_size == 0 ||
        old_size > MMAP_MAX_LEN || new_size > MMAP_MAX_LEN)
        return (u64)-err_inval;
    if ((flags & ~(MREMAP_MAYMOVE | MREMAP_FIXED)) != 0)
        return (u64)-err_inval;
    if ((flags & MREMAP_FIXED) && !(flags & MREMAP_MAYMOVE))
        return (u64)-err_inval;
    u64 old_aligned = (old_size + 4095ULL) & ~4095ULL;
    u64 new_aligned = (new_size + 4095ULL) & ~4095ULL;
    if (old_addr < MMAP_MIN_ADDR || old_addr > MMAP_MAX_ADDR - old_aligned)
        return (u64)-err_fault;
    if (flags & MREMAP_FIXED)
    {
        if ((new_addr_req & 0xFFFULL) != 0 || new_addr_req < MMAP_MIN_ADDR ||
            new_addr_req > MMAP_MAX_ADDR - new_aligned)
            return (u64)-err_inval;
        if (old_addr < new_addr_req + new_aligned && new_addr_req < old_addr + old_aligned)
            return (u64)-err_inval;
    }
    struct task_vm *vm = cur_task->vm_;
    u64 *pml4 = (u64 *)cur_task->cr3_;
    u32 vma_prot = 0;
    u32 vma_flags = 0;
    struct vfs_node *fnode = 0;
    u64 foff = 0;
    u64 flen = 0;
    bool is_in_place_grow = false;
    bool is_eager_in_place = false;
    irq_flags_t vf;
    spin_lock_irqsave(&vm->vm_lock__, &vf);
    struct vm_area *src_v = vma__lookup_covering_locked(vm, old_addr, old_addr + old_aligned);
    if (!src_v)
    {
        spin_unlock_irqrestore(&vm->vm_lock__, vf);
        return (u64)-err_fault;
    }
    if (src_v->flags_ & VMA_FLAG_TIN)
    {
        spin_unlock_irqrestore(&vm->vm_lock__, vf);
        return (u64)-err_inval;
    }
    vma_prot = src_v->prot_;
    vma_flags = src_v->flags_;
    fnode = src_v->file_node_;
    if (fnode)
    {
        u64 rel = old_addr - src_v->start_;
        foff = src_v->file_off_ + rel;
        flen = (src_v->file_len_ > rel) ? (src_v->file_len_ - rel) : 0ULL;
        __sync_add_and_fetch(&fnode->refcount_, 1);
    }
    if (!(flags & MREMAP_FIXED) && new_aligned == old_aligned)
    {
        spin_unlock_irqrestore(&vm->vm_lock__, vf);
        if (fnode)
            vfs__rel_node(fnode);
        return old_addr;
    }
    if (!(flags & MREMAP_FIXED) && new_aligned > old_aligned &&
        src_v->end_ == old_addr + old_aligned &&
        old_addr <= MMAP_MAX_ADDR - new_aligned &&
        is_vma_range_free_locked(vm, old_addr + old_aligned, old_addr + new_aligned))
    {
        if ((vma_flags & (VMA_FLAG_LAZY_ANON | VMA_FLAG_LAZY_FILE)) != 0)
        {
            src_v->end_ = old_addr + new_aligned;
            vma__sync_high_locked(vm);
            is_in_place_grow = true;
        }
        else if (!(vma_flags & VMA_FLAG_SHARED))
        {
            src_v->end_ = old_addr + new_aligned;
            vma__sync_high_locked(vm);
            is_in_place_grow = true;
            is_eager_in_place = true;
        }
    }
    spin_unlock_irqrestore(&vm->vm_lock__, vf);
    if (is_in_place_grow)
    {
        if (is_eager_in_place)
        {
            u64 add_pages = (new_aligned - old_aligned) / 4096ULL;
            if (!is_mmap_map_zero_tail(pml4, old_addr + old_aligned, add_pages, vma_prot, vma_flags))
            {
                struct vm_area *err_drop = 0;
                spin_lock_irqsave(&vm->vm_lock__, &vf);
                vma__rm_range_locked(vm, old_addr + old_aligned, old_addr + new_aligned, &err_drop);
                spin_unlock_irqrestore(&vm->vm_lock__, vf);
                vma__free_list(err_drop);
                if (fnode)
                    vfs__rel_node(fnode);
                return (u64)-err_nomem;
            }
        }
        if (fnode)
            vfs__rel_node(fnode);
        return old_addr;
    }
    if (!(flags & MREMAP_FIXED) && new_aligned < old_aligned)
    {
        int fl_rc = mmap__flush_vm_range(vm, pml4, old_addr + new_aligned, old_aligned - new_aligned, false);
        if (fl_rc != 0)
        {
            if (fnode)
                vfs__rel_node(fnode);
            return (u64)fl_rc;
        }
        struct vm_area *dropped = 0;
        spin_lock_irqsave(&vm->vm_lock__, &vf);
        int rm_rc = vma__rm_range_locked(vm, old_addr + new_aligned, old_addr + old_aligned, &dropped);
        spin_unlock_irqrestore(&vm->vm_lock__, vf);
        vma__free_list(dropped);
        if (rm_rc != 0)
        {
            if (fnode)
                vfs__rel_node(fnode);
            return (u64)rm_rc;
        }
        vmm__unmap_range(pml4, old_addr + new_aligned, (old_aligned - new_aligned) / 4096ULL);
        if (fnode)
            vfs__rel_node(fnode);
        return old_addr;
    }
    if (!(flags & MREMAP_MAYMOVE))
    {
        if (fnode)
            vfs__rel_node(fnode);
        return (u64)-err_nomem;
    }
    // disallow moving or growing file-backed MAP_SHARED mappings
    if (vma_flags & VMA_FLAG_SHARED)
    {
        bool has_shared_file = false;
        irq_flags_t sf;
        spin_lock_irqsave(&mmap_shared_lock__, &sf);
        for (struct mmap_shared_region *sr = vm->mmap_shared_; sr; sr = sr->next_)
        {
            if (sr->vaddr_ < old_addr + old_aligned && sr->vaddr_ + sr->aligned_len_ > old_addr)
            {
                has_shared_file = true;
                break;
            }
        }
        spin_unlock_irqrestore(&mmap_shared_lock__, sf);
        if (has_shared_file)
        {
            if (fnode)
                vfs__rel_node(fnode);
            return (u64)-err_inval;
        }
    }
    if (flags & MREMAP_FIXED)
    {
        int fl_rc = mmap__flush_vm_range(vm, pml4, new_addr_req, new_aligned, false);
        if (fl_rc != 0)
        {
            if (fnode)
                vfs__rel_node(fnode);
            return (u64)fl_rc;
        }
    }
    u64 dst_va = 0;
    struct vm_area *dropped = 0;
    spin_lock_irqsave(&vm->vm_lock__, &vf);
    src_v = vma__lookup_covering_locked(vm, old_addr, old_addr + old_aligned);
    if (!src_v || (src_v->flags_ & VMA_FLAG_TIN))
    {
        spin_unlock_irqrestore(&vm->vm_lock__, vf);
        if (fnode)
            vfs__rel_node(fnode);
        return (u64)-err_fault;
    }
    if (flags & MREMAP_FIXED)
    {
        if (is_vma_range_tin_locked(vm, new_addr_req, new_addr_req + new_aligned))
        {
            spin_unlock_irqrestore(&vm->vm_lock__, vf);
            if (fnode)
                vfs__rel_node(fnode);
            return (u64)-err_inval;
        }
        dst_va = new_addr_req;
    }
    else
    {
        if (vma__pick_va_locked(vm, new_aligned, &dst_va) != 0)
        {
            spin_unlock_irqrestore(&vm->vm_lock__, vf);
            if (fnode)
                vfs__rel_node(fnode);
            return (u64)-err_nomem;
        }
    }
    u64 new_flen = (flen > new_aligned) ? new_aligned : flen;
    if (fnode)
        __sync_add_and_fetch(&fnode->refcount_, 1);
    int ins_rc = vma__ins_file_locked(vm, dst_va, dst_va + new_aligned, vma_prot, vma_flags, fnode, foff, new_flen, &dropped);
    spin_unlock_irqrestore(&vm->vm_lock__, vf);
    vma__free_list(dropped);
    if (ins_rc != 0)
    {
        if (fnode)
        {
            vfs__rel_node(fnode);
            vfs__rel_node(fnode);
        }
        return (u64)ins_rc;
    }
    if (flags & MREMAP_FIXED)
        vmm__unmap_range(pml4, dst_va, new_aligned / 4096ULL);
    u64 move_bytes = (new_aligned < old_aligned) ? new_aligned : old_aligned;
    u64 move_pages = move_bytes / 4096ULL;
    if (!vmm__move_pages(pml4, old_addr, dst_va, move_pages))
    {
        struct vm_area *err_drop = 0;
        spin_lock_irqsave(&vm->vm_lock__, &vf);
        vma__rm_range_locked(vm, dst_va, dst_va + new_aligned, &err_drop);
        spin_unlock_irqrestore(&vm->vm_lock__, vf);
        vma__free_list(err_drop);
        if (fnode)
            vfs__rel_node(fnode);
        return (u64)-err_nomem;
    }
    if (new_aligned > old_aligned && !(vma_flags & (VMA_FLAG_LAZY_ANON | VMA_FLAG_LAZY_FILE)))
    {
        u64 add_pages = (new_aligned - old_aligned) / 4096ULL;
        if (!is_mmap_map_zero_tail(pml4, dst_va + old_aligned, add_pages, vma_prot, vma_flags))
        {
            (void)vmm__move_pages(pml4, dst_va, old_addr, move_pages);
            struct vm_area *err_drop = 0;
            spin_lock_irqsave(&vm->vm_lock__, &vf);
            vma__rm_range_locked(vm, dst_va, dst_va + new_aligned, &err_drop);
            spin_unlock_irqrestore(&vm->vm_lock__, vf);
            vma__free_list(err_drop);
            if (fnode)
                vfs__rel_node(fnode);
            return (u64)-err_nomem;
        }
    }
    if (new_aligned < old_aligned)
        vmm__unmap_range(pml4, old_addr + new_aligned, (old_aligned - new_aligned) / 4096ULL);
    struct vm_area *old_drop = 0;
    spin_lock_irqsave(&vm->vm_lock__, &vf);
    vma__rm_range_locked(vm, old_addr, old_addr + old_aligned, &old_drop);
    spin_unlock_irqrestore(&vm->vm_lock__, vf);
    vma__free_list(old_drop);
    if (fnode)
        vfs__rel_node(fnode);
    return dst_va;
}

// end