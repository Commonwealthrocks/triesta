// mmap.c
// last updated: 04/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "core/lock.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "mm/heap.h"
#include "fs/vfs.h"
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
    u64 prev_mmap_end = 0;
    bool bumped_mmap = false;
    u64 aligned_len = (kargs.length_ + 4095ULL) & ~4095ULL;
    irq_flags_t vm_flags = 0;
    if (cur_task->vm_)
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
    if (kargs.flags_ & MAP_FIXED)
    {
        vaddr = (u64)kargs.addr_;
        if (vaddr < MMAP_MIN_ADDR || vaddr > MMAP_MAX_ADDR - aligned_len ||
            (vaddr & 0xFFFULL) != 0)
        {
            if (cur_task->vm_)
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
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
            if (cur_task->vm_)
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
            if (file_node)
                vfs__rel_node(file_node);
            return (u64)MAP_FAILED;
        }
        prev_mmap_end = task__mmap_end(cur_task);
        bumped_mmap = true;
        cur_task->mmap_end_ = vaddr + aligned_len;
        if (cur_task->vm_)
            cur_task->vm_->mmap_end_ = vaddr + aligned_len;
    }
    if (cur_task->vm_)
    {
        if (kargs.flags_ & MAP_FIXED)
        {
            if (tin_mem__on_munmap(cur_task->vm_, vaddr, aligned_len) != 0)
            {
                spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
        }
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
    }
    u64 num_pages = (kargs.length_ + 4095ULL) / 4096ULL;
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
    for (u64 i = 0; i < num_pages; i++)
    {
        u64 map_phys = 0;
        if (is_mmio_map)
        {
            map_phys = file_node->mmap_phys_(file_node, (u64)kargs.offset_ + i * 4096ULL);
            if (!map_phys)
            {
                for (u64 j = 0; j < i; j++)
                    vmm__unmap_page((u64 *)cur_task->cr3_, vaddr + j * 4096ULL);
                if (bumped_mmap && cur_task->vm_)
                {
                    spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                    if (cur_task->vm_->mmap_end_ == vaddr + aligned_len)
                    {
                        cur_task->mmap_end_ = prev_mmap_end;
                        cur_task->vm_->mmap_end_ = prev_mmap_end;
                    }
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
                for (u64 j = 0; j < i; j++)
                    vmm__unmap_page((u64 *)cur_task->cr3_, vaddr + j * 4096ULL);
                if (bumped_mmap && cur_task->vm_)
                {
                    spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                    if (cur_task->vm_->mmap_end_ == vaddr + aligned_len)
                    {
                        cur_task->mmap_end_ = prev_mmap_end;
                        cur_task->vm_->mmap_end_ = prev_mmap_end;
                    }
                    spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                }
                if (file_node)
                    vfs__rel_node(file_node);
                return (u64)MAP_FAILED;
            }
            memset(phys, 0, 4096);
            if (is_file_backed)
            {
                u64 remaining = kargs.length_ - i * 4096ULL;
                u32 to_read = (remaining > 4096ULL) ? 4096U : (u32)remaining;
                int r = file_node->read_(file_node, (u64)kargs.offset_ + i * 4096ULL, to_read, (u8 *)phys);
                if (r < 0)
                {
                    pmm__mfree_page(phys);
                    for (u64 j = 0; j < i; j++)
                        vmm__unmap_page((u64 *)cur_task->cr3_, vaddr + j * 4096ULL);
                    if (bumped_mmap && cur_task->vm_)
                    {
                        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                        if (cur_task->vm_->mmap_end_ == vaddr + aligned_len)
                        {
                            cur_task->mmap_end_ = prev_mmap_end;
                            cur_task->vm_->mmap_end_ = prev_mmap_end;
                        }
                        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
                    }
                    vfs__rel_node(file_node);
                    return (u64)MAP_FAILED;
                }
            }
            map_phys = (u64)phys;
        }
        if (kargs.flags_ & MAP_FIXED)
        {
            if (cur_task->vm_)
                mmap__flush_vm_range(cur_task->vm_, (u64 *)cur_task->cr3_, vaddr + i * 4096ULL, 4096ULL, false);
            vmm__unmap_page((u64 *)cur_task->cr3_, vaddr + i * 4096ULL);
        }
        if (!vmm__map_page((u64 *)cur_task->cr3_, vaddr + i * 4096ULL, map_phys, vmm_flags))
        {
            if (!is_mmio_map)
                pmm__mfree_page((void *)map_phys);
            for (u64 j = 0; j < i; j++)
                vmm__unmap_page((u64 *)cur_task->cr3_, vaddr + j * 4096ULL);
            if (bumped_mmap && cur_task->vm_)
            {
                spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
                if (cur_task->vm_->mmap_end_ == vaddr + aligned_len)
                {
                    cur_task->mmap_end_ = prev_mmap_end;
                    cur_task->vm_->mmap_end_ = prev_mmap_end;
                }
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
    if (cur_task->vm_)
    {
        mmap__flush_vm_range(cur_task->vm_, (u64 *)cur_task->cr3_, addr, num_pages * 4096ULL, false);
        irq_flags_t vm_flags = 0;
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        int mrc = tin_mem__on_munmap(cur_task->vm_, addr, num_pages * 4096ULL);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        if (mrc != 0)
            return (u64)mrc;
    }
    for (u64 i = 0; i < num_pages; i++)
        vmm__unmap_page((u64 *)cur_task->cr3_, addr + i * 4096ULL);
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
    bool allow_user = (prot & (PROT_READ | PROT_WRITE | PROT_EXEC)) != 0;
    int res = vmm__mprotect_pages_ex((u64 *)cur_task->cr3_, addr, num_pages, allow_user, (prot & PROT_WRITE) != 0, (prot & PROT_EXEC) != 0);
    if (res == 0 && cur_task->vm_)
    {
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        tin_mem__update_mprotect(cur_task->vm_, addr, num_pages * 4096ULL, (prot & PROT_WRITE) != 0, (prot & PROT_EXEC) != 0);
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
    }
    return (u64)res;
}

// end