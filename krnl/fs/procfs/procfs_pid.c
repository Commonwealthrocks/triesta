// procfs_pid.c
// last updated: 27/12/2026
#include "procfs_internal.h"
#include "posix/errno.h"
#include "core/lock.h"
#include "core/task_internal.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "mm/vmm.h"
#define PROC_MAX_MAP_RANGES 4096
struct proc_map_range
{
    u64 start_;
    u64 end_;
    u64 flags_;
};
struct proc_fd_snap
{
    int fd_;
    char name_[64];
    u64 pos_;
    u64 size_;
};
char *proc__gen_pid_status(int pid, u32 *out_len)
{
    struct proc_task_snap s;
    proc__snap_task(pid, &s);
    if (!s.is_found_)
        return 0;
    const char *uname = s.username_[0] ? s.username_ : (s.uid_ == 0 ? "root" : "user");
    char st_str[2] = {proc__state_char(s.state_, s.is_stopped_), '\0'};
    struct proc_buf pb = {0, 0, 0};
    proc__buf_append(&pb, "Name:\t");
    proc__buf_append(&pb, s.cmdline_[0] ? s.cmdline_ : "<kernel>");
    proc__buf_append(&pb, "\nState:\t");
    proc__buf_append(&pb, st_str);
    proc__buf_append(&pb, "\nPID:\t");
    proc__buf_append_num(&pb, (u64)s.pid_, 10);
    proc__buf_append(&pb, "\nPPID:\t");
    proc__buf_append_num(&pb, (u64)s.ppid_, 10);
    proc__buf_append(&pb, "\nPGID:\t");
    proc__buf_append_num(&pb, (u64)s.pgid_, 10);
    proc__buf_append(&pb, "\nSID:\t");
    proc__buf_append_num(&pb, (u64)s.sid_, 10);
    proc__buf_append(&pb, "\nUID:\t");
    proc__buf_append_num(&pb, s.uid_, 10);
    proc__buf_append(&pb, "\t");
    proc__buf_append_num(&pb, s.euid_, 10);
    proc__buf_append(&pb, "\t");
    proc__buf_append_num(&pb, s.suid_, 10);
    proc__buf_append(&pb, "\t");
    proc__buf_append_num(&pb, s.euid_, 10);
    proc__buf_append(&pb, "\nGID:\t");
    proc__buf_append_num(&pb, s.gid_, 10);
    bool is_redacted = (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && (u32)cur_task->euid_ != s.euid_);
    proc__buf_append(&pb, "\nUser:\t");
    proc__buf_append(&pb, uname);
    proc__buf_append(&pb, "\nCWD:\t");
    proc__buf_append(&pb, is_redacted ? "(redacted)" : (s.cwd_[0] ? s.cwd_ : "/"));
    proc__buf_append(&pb, "\nCPU:\t");
    proc__buf_append_num(&pb, (u64)s.assigned_cpu_, 10);
    proc__buf_append(&pb, "\nHeapEnd:\t0x");
    proc__buf_append_num(&pb, is_redacted ? 0ULL : s.heap_end_, 16);
    proc__buf_append(&pb, "\n");
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_pid_cmdline(int pid, u32 *out_len)
{
    struct proc_task_snap s;
    proc__snap_task(pid, &s);
    if (!s.is_found_)
        return 0;
    struct proc_buf pb = {0, 0, 0};
    proc__buf_append(&pb, s.cmdline_[0] ? s.cmdline_ : "<kernel>");
    proc__buf_append(&pb, "\n");
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_pid_stat(int pid, u32 *out_len)
{
    struct proc_task_snap s;
    proc__snap_task(pid, &s);
    if (!s.is_found_)
        return 0;
    const char *comm = s.cmdline_[0] ? s.cmdline_ : "kernel";
    char st_str[2] = {proc__state_char(s.state_, s.is_stopped_), '\0'};
    struct proc_buf pb = {0, 0, 0};
    proc__buf_append_num(&pb, (u64)s.pid_, 10);
    proc__buf_append(&pb, " (");
    proc__buf_append(&pb, comm);
    proc__buf_append(&pb, ") ");
    proc__buf_append(&pb, st_str);
    proc__buf_append(&pb, " ");
    proc__buf_append_num(&pb, (u64)s.ppid_, 10);
    proc__buf_append(&pb, " ");
    proc__buf_append_num(&pb, (u64)s.uid_, 10);
    bool is_redacted = (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 && (u32)cur_task->euid_ != s.euid_);
    proc__buf_append(&pb, " ");
    proc__buf_append_num(&pb, (u64)s.assigned_cpu_, 10);
    proc__buf_append(&pb, " ");
    proc__buf_append_num(&pb, is_redacted ? 0ULL : s.heap_end_, 10);
    proc__buf_append(&pb, "\n");
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_pid_maps(int pid, u32 *out_len, int *out_err)
{
    if (out_err)
        *out_err = -err_nomem;
    struct proc_map_range *ranges =
        (struct proc_map_range *)malloc_kern(sizeof(struct proc_map_range) * PROC_MAX_MAP_RANGES);
    if (!ranges)
        return 0;
    int range_count = 0;
    bool is_allowed = false;
    bool is_found = false;
    u32 caller_euid = cur_task ? (u32)cur_task->euid_ : 0;
    struct task_vm *target_vm = 0;
    extern struct task *task_queue__;
    extern int kern_pdpt_cnt__;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *t = task_queue__;
        do
        {
            if (t->pid_ == pid)
            {
                is_found = true;
                if (caller_euid == 0 || (caller_euid == (u32)t->euid_ && (u32)t->euid_ == (u32)t->uid_ && (u32)t->euid_ == (u32)t->suid_ && (u32)t->egid_ == (u32)t->gid_ && (u32)t->egid_ == (u32)t->sgid_))
                {
                    is_allowed = true;
                    if (t->state_ != _task_dead && t->is_ring3_ && t->vm_)
                    {
                        target_vm = t->vm_;
                        __sync_add_and_fetch(&target_vm->refcount_, 1);
                    }
                }
                break;
            }
            t = t->global_next_;
        } while (t && t != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    if (target_vm)
    {
        irq_flags_t vmf = 0;
        spin_lock_irqsave(&target_vm->vm_lock__, &vmf);
        u64 cr3 = target_vm->cr3_;
        if (cr3 && cr3 != (u64)kern_pml4__)
        {
            u64 *pml4 = (u64 *)(cr3 & ~0xFFFULL);
            for (int i = 0; i < 256; i++)
            {
                if (i == 1 || i == 2 || !(pml4[i] & PAGE_PRESENT))
                    continue;
                u64 *pdpt = (u64 *)(pml4[i] & PTE_ADDR_MASK);
                int start_j = (i == 0) ? kern_pdpt_cnt__ : 0;
                for (int j = start_j; j < 512; j++)
                {
                    if (!(pdpt[j] & PAGE_PRESENT))
                        continue;
                    if (pdpt[j] & (1ULL << 7))
                        continue;
                    u64 *pd = (u64 *)(pdpt[j] & PTE_ADDR_MASK);
                    for (int k = 0; k < 512; k++)
                    {
                        if (!(pd[k] & PAGE_PRESENT))
                            continue;
                        if (pd[k] & (1ULL << 7))
                            continue;
                        u64 *pt = (u64 *)(pd[k] & PTE_ADDR_MASK);
                        for (int l = 0; l < 512; l++)
                        {
                            u64 pte = pt[l];
                            if (!(pte & PAGE_PRESENT) || !(pte & PAGE_USER))
                                continue;
                            u64 vaddr = ((u64)i << 39) | ((u64)j << 30) | ((u64)k << 21) | ((u64)l << 12);
                            u64 pflags = pte & (PAGE_WRITE | PAGE_NX | PAGE_SHARED | PAGE_COW);
                            if (range_count > 0 &&
                                ranges[range_count - 1].end_ == vaddr &&
                                ranges[range_count - 1].flags_ == pflags)
                            {
                                ranges[range_count - 1].end_ = vaddr + 4096ULL;
                            }
                            else if (range_count < PROC_MAX_MAP_RANGES)
                            {
                                ranges[range_count].start_ = vaddr;
                                ranges[range_count].end_ = vaddr + 4096ULL;
                                ranges[range_count].flags_ = pflags;
                                range_count++;
                            }
                        }
                    }
                }
            }
        }
        spin_unlock_irqrestore(&target_vm->vm_lock__, vmf);
        task_vm__put(target_vm);
    }
    if (!is_found)
    {
        mfree_kern(ranges);
        if (out_err)
            *out_err = -err_noent;
        return 0;
    }
    if (!is_allowed)
    {
        mfree_kern(ranges);
        if (out_err)
            *out_err = -err_acces;
        return 0;
    }
    struct proc_buf pb = {0, 0, 0};
    if (proc__buf_ensure(&pb, 256) != 0)
    {
        mfree_kern(ranges);
        return 0;
    }
    for (int i = 0; i < range_count; i++)
    {
        char perm[5];
        perm[0] = 'r';
        perm[1] = (ranges[i].flags_ & PAGE_WRITE) ? 'w' : ((ranges[i].flags_ & PAGE_COW) ? 'w' : '-');
        perm[2] = (ranges[i].flags_ & PAGE_NX) ? '-' : 'x';
        perm[3] = (ranges[i].flags_ & PAGE_SHARED) ? 's' : 'p';
        perm[4] = '\0';
        proc__buf_append(&pb, "0x");
        proc__buf_append_num(&pb, ranges[i].start_, 16);
        proc__buf_append(&pb, "-0x");
        proc__buf_append_num(&pb, ranges[i].end_, 16);
        proc__buf_append(&pb, " ");
        proc__buf_append(&pb, perm);
        proc__buf_append(&pb, "\n");
    }
    mfree_kern(ranges);
    if (out_err)
        *out_err = 0;
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}
char *proc__gen_pid_fd(int pid, u32 *out_len, int *out_err)
{
    if (out_err)
        *out_err = -err_nomem;
    struct proc_fd_snap *fds =
        (struct proc_fd_snap *)malloc_kern(sizeof(struct proc_fd_snap) * MAX_FD);
    int *fd_nums = (int *)malloc_kern(sizeof(int) * MAX_FD);
    char (*fd_names)[64] = (char (*)[64])malloc_kern(64 * MAX_FD);
    u64 *fd_pos = (u64 *)malloc_kern(sizeof(u64) * MAX_FD);
    u64 *fd_sz = (u64 *)malloc_kern(sizeof(u64) * MAX_FD);
    if (!fds || !fd_nums || !fd_names || !fd_pos || !fd_sz)
    {
        if (fds)
            mfree_kern(fds);
        if (fd_nums)
            mfree_kern(fd_nums);
        if (fd_names)
            mfree_kern(fd_names);
        if (fd_pos)
            mfree_kern(fd_pos);
        if (fd_sz)
            mfree_kern(fd_sz);
        return 0;
    }
    int fd_count = 0;
    bool is_allowed = false;
    bool is_found = false;
    u32 caller_euid = cur_task ? (u32)cur_task->euid_ : 0;
    extern struct task *task_queue__;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *t = task_queue__;
        do
        {
            if (t->pid_ == pid)
            {
                is_found = true;
                if (caller_euid == 0 || (caller_euid == (u32)t->euid_ && (u32)t->euid_ == (u32)t->uid_ && (u32)t->euid_ == (u32)t->suid_ && (u32)t->egid_ == (u32)t->gid_ && (u32)t->egid_ == (u32)t->sgid_))
                {
                    is_allowed = true;
                    if (t->state_ != _task_dead)
                    {
                        fd_count = vfs__snapshot_task_fds(t, fd_nums, fd_names, fd_pos, fd_sz, MAX_FD);
                        for (int i = 0; i < fd_count; i++)
                        {
                            fds[i].fd_ = fd_nums[i];
                            memcpy(fds[i].name_, fd_names[i], 64);
                            fds[i].pos_ = fd_pos[i];
                            fds[i].size_ = fd_sz[i];
                        }
                    }
                }
                break;
            }
            t = t->global_next_;
        } while (t && t != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    mfree_kern(fd_nums);
    mfree_kern(fd_names);
    mfree_kern(fd_pos);
    mfree_kern(fd_sz);
    if (!is_found)
    {
        mfree_kern(fds);
        if (out_err)
            *out_err = -err_noent;
        return 0;
    }
    if (!is_allowed)
    {
        mfree_kern(fds);
        if (out_err)
            *out_err = -err_acces;
        return 0;
    }
    struct proc_buf pb = {0, 0, 0};
    if (proc__buf_ensure(&pb, 128) != 0)
    {
        mfree_kern(fds);
        return 0;
    }
    for (int i = 0; i < fd_count; i++)
    {
        proc__buf_append_num(&pb, (u64)fds[i].fd_, 10);
        proc__buf_append(&pb, "\t");
        proc__buf_append(&pb, fds[i].name_);
        proc__buf_append(&pb, "\tpos=");
        proc__buf_append_num(&pb, fds[i].pos_, 10);
        proc__buf_append(&pb, "\tsize=");
        proc__buf_append_num(&pb, fds[i].size_, 10);
        proc__buf_append(&pb, "\n");
    }
    mfree_kern(fds);
    if (out_err)
        *out_err = 0;
    if (out_len)
        *out_len = pb.len_;
    return pb.data_;
}

// end