// mmap.c
// last updated: 18/11/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "fs/vfs.h"
#include "drivers/terminal.h"
#include "dlib/string.h"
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
    bool is_file_backed = !(kargs.flags_ & MAP_ANONYMOUS);
    u32 orig_pos = 0;
    if (is_file_backed)
    {
        if (kargs.offset_ < 0 || kargs.fd_ < 0 || kargs.fd_ >= MAX_FD ||
            !cur_task->fds_[kargs.fd_])
            return (u64)MAP_FAILED;
        if ((cur_task->fds_[kargs.fd_]->flags_ & 3U) == O_WRONLY)
            return (u64)MAP_FAILED;
        orig_pos = cur_task->fds_[kargs.fd_]->position_;
        if (vfs__seek2(kargs.fd_, kargs.offset_, SEEK_SET) < 0)
        {
            cur_task->fds_[kargs.fd_]->position_ = orig_pos;
            return (u64)MAP_FAILED;
        }
    }
    u64 vaddr = 0;
    u64 aligned_len = (kargs.length_ + 4095ULL) & ~4095ULL;
    if (kargs.flags_ & MAP_FIXED)
    {
        vaddr = (u64)kargs.addr_;
        if (vaddr < MMAP_MIN_ADDR || vaddr > MMAP_MAX_ADDR - aligned_len ||
            (vaddr & 0xFFFULL) != 0)
        {
            if (is_file_backed)
                cur_task->fds_[kargs.fd_]->position_ = orig_pos;
            return (u64)MAP_FAILED;
        }
    }
    else
    {
        if (cur_task->mmap_end_ < MMAP_MIN_ADDR)
            cur_task->mmap_end_ = MMAP_MIN_ADDR;
        vaddr = (cur_task->mmap_end_ + 4095ULL) & ~4095ULL;
        if (vaddr > MMAP_MAX_ADDR - aligned_len)
        {
            if (is_file_backed)
                cur_task->fds_[kargs.fd_]->position_ = orig_pos;
            return (u64)MAP_FAILED;
        }
        cur_task->mmap_end_ = vaddr + aligned_len;
    }
    if ((kargs.prot_ & (PROT_WRITE | PROT_EXEC)) == (PROT_WRITE | PROT_EXEC))
    {
        if (is_file_backed)
            cur_task->fds_[kargs.fd_]->position_ = orig_pos;
        return (u64)MAP_FAILED;
    }
    u64 num_pages = (kargs.length_ + 4095ULL) / 4096ULL;
    u64 vmm_flags = PAGE_PRESENT | PAGE_USER;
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
            if (is_file_backed)
                cur_task->fds_[kargs.fd_]->position_ = orig_pos;
            return (u64)MAP_FAILED;
        }
        memset(phys, 0, 4096);
        if (is_file_backed)
        {
            u64 remaining = kargs.length_ - i * 4096ULL;
            int to_read = (remaining > 4096ULL) ? 4096 : (int)remaining;
            vfs__read(kargs.fd_, (u8 *)phys, to_read);
        }
        if (kargs.flags_ & MAP_FIXED)
            vmm__unmap_page((u64 *)cur_task->cr3_, vaddr + i * 4096ULL);
        if (!vmm__map_page((u64 *)cur_task->cr3_, vaddr + i * 4096ULL, (u64)phys, vmm_flags))
        {
            pmm__mfree_page(phys);
            for (u64 j = 0; j < i; j++)
                vmm__unmap_page((u64 *)cur_task->cr3_, vaddr + j * 4096ULL);
            if (is_file_backed)
                cur_task->fds_[kargs.fd_]->position_ = orig_pos;
            return (u64)MAP_FAILED;
        }
    }
    if (is_file_backed)
        cur_task->fds_[kargs.fd_]->position_ = orig_pos;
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
    u64 *pml4 = (u64 *)cur_task->cr3_;
    for (u64 i = 0; i < num_pages; i++)
    {
        u64 page_vaddr = addr + i * 4096ULL;
        u64 *pte = vmm__fetch_pte(pml4, page_vaddr);
        if (!pte || !(*pte & PAGE_PRESENT) || !(*pte & PAGE_USER))
            return (u64)-err_nomem;
    }
    for (u64 i = 0; i < num_pages; i++)
    {
        u64 page_vaddr = addr + i * 4096ULL;
        u64 *pte = vmm__fetch_pte(pml4, page_vaddr);
        if (!pte || !(*pte & PAGE_PRESENT))
            return (u64)-err_nomem;
        u64 val = *pte;
        u64 paddr = val & PTE_ADDR_MASK;
        if (prot & PROT_WRITE)
        {
            if ((val & PAGE_COW) || (!(val & PAGE_SHARED) && pmm__fetch_ref(paddr) > 1))
            {
                void *new_page = pmm__malloc_page();
                if (!new_page)
                    return (u64)-err_nomem;
                memcpy(new_page, (const void *)paddr, 4096);
                pmm__dec_ref(paddr);
                val = ((u64)new_page & PTE_ADDR_MASK) | (val & ~PTE_ADDR_MASK);
            }
            val &= ~PAGE_COW;
            val |= PAGE_WRITE;
        }
        else
        {
            val &= ~(PAGE_WRITE | PAGE_COW);
        }
        if (prot & PROT_EXEC)
            val &= ~PAGE_NX;
        else
            val |= PAGE_NX;
        *pte = val;
        __asm__ __volatile__("invlpg (%0)" : : "r"(page_vaddr) : "memory");
    }
    smp__tlb_shootdown((u64)pml4, 0);
    return 0;
}

// end