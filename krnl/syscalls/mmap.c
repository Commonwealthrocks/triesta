// mmap.c
// last updated: 25/11/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "core/lock.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "fs/vfs.h"
#include "drivers/terminal.h"
#include "dlib/string.h"
#include "tin/tin_obj.h"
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
        if (!file_node || (file_node->flags_ & 3U) == O_WRONLY || !file_node->read_)
        {
            if (file_node)
                vfs__rel_node(file_node);
            return (u64)MAP_FAILED;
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
    if (kargs.prot_ & PROT_WRITE)
        vmm_flags |= PAGE_WRITE;
    if (!(kargs.prot_ & PROT_EXEC))
        vmm_flags |= PAGE_NX;
    for (u64 i = 0; i < num_pages; i++)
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
        if (kargs.flags_ & MAP_FIXED)
            vmm__unmap_page((u64 *)cur_task->cr3_, vaddr + i * 4096ULL);
        if (!vmm__map_page((u64 *)cur_task->cr3_, vaddr + i * 4096ULL, (u64)phys, vmm_flags))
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
            if (file_node)
                vfs__rel_node(file_node);
            return (u64)MAP_FAILED;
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
    irq_flags_t vm_flags = 0;
    if (cur_task->vm_)
    {
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        int check_rc = tin_mem__check_mprotect(cur_task->vm_, addr, num_pages * 4096ULL, (prot & PROT_WRITE) != 0, (prot & PROT_EXEC) != 0);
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