// sys_proc.c
// last updated: 26/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "security/sandbox.h"
#include "arch/cpu.h"
#include "core/lock.h"
#include "core/task.h"
#include "core/futex.h"
#include "tin/tin_handle.h"
#include "tin/tin_obj.h"
#include "core/wait.h"
#include "drivers/loop.h"
#include "mm/pmm.h"
#include "mm/vmm.h"
#include "mm/heap.h"
#include "fs/vfs.h"
#include "dlib/string.h"
#include "exec/elf.h"
extern struct task *task_queue__;
extern smp_spinlock_t global_task_lock__;
struct wait_queue waitpid_wq = {SMP_SPINLOCK_INIT, 0};
#define USER_HEAP_BASE 0x800000000ULL
#define USER_MAX_HEAP (USER_HEAP_BASE + 4096ULL * 1024ULL * 1024ULL)
#define WNOHANG 1
#define EXECVE_ARG_MAX_BYTES (2 * 1024 * 1024)
#define EXECVE_MAX_VEC 65536
u64 sys_exit_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (cur_task)
        task__kill_thread_group(cur_task->tgid_, cur_task);
    task__terminate_cur((int)arg1, 0);
    return 0;
}
u64 sys_exec_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char *kpath = vfs__path_alloc();
    char *safe_exec = vfs__path_alloc();
    if (!kpath || !safe_exec)
    {
        vfs__path_free(kpath);
        vfs__path_free(safe_exec);
        return (u64)-err_nomem;
    }
    isize plen = uaccess__str_from_user(kpath, (const char *)arg1, VFS_PATH_MAX);
    if (plen < 0)
    {
        vfs__path_free(kpath);
        vfs__path_free(safe_exec);
        return (u64)plen;
    }
    char kargs[1024];
    if (arg2)
    {
        isize alen = uaccess__str_from_user(kargs, (const char *)arg2, sizeof(kargs));
        if (alen < 0)
        {
            vfs__path_free(kpath);
            vfs__path_free(safe_exec);
            return (u64)((alen == -err_nametoolong) ? -err_2big : alen);
        }
    }
    else
    {
        kargs[0] = '\0';
    }
    int uerr = -err_acces;
    if (!is_unveil_canon_ok(cur_task, kpath, true, UNVEIL_READ | UNVEIL_EXEC, &uerr))
    {
        vfs__path_free(kpath);
        vfs__path_free(safe_exec);
        return (u64)uerr;
    }
    int crc = vfs__resolve_canon(kpath, true, safe_exec, VFS_PATH_MAX);
    if (crc < 0)
    {
        vfs__path_free(kpath);
        vfs__path_free(safe_exec);
        return (u64)crc;
    }
    bool is_noex = is_vfs_path_noexec(safe_exec);
    vfs__path_free(safe_exec);
    if (is_noex)
    {
        vfs__path_free(kpath);
        return (u64)-err_acces;
    }
    struct task *child = elf__load_exec(kpath, kargs);
    vfs__path_free(kpath);
    if (!child)
        return (u64)-err_noexec;
    int child_pid = child->pid_;
    if (arg3 == 1)
        return (u64)child_pid;
    int prev_fg_pid = 0;
    {
        irq_flags_t fgf;
        spin_lock_irqsave(&global_task_lock__, &fgf);
        prev_fg_pid = fg_task__ ? fg_task__->pid_ : 0;
        fg_task__ = child;
        spin_unlock_irqrestore(&global_task_lock__, fgf);
    }
    int child_exit_code = 0;
    while (1)
    {
        bool is_live = false;
        struct task *dead_match = 0;
        irq_flags_t flags;
        spin_lock_irqsave(&global_task_lock__, &flags);
        if (task_queue__)
        {
            struct task *curr = task_queue__;
            do
            {
                if (curr->pid_ == child_pid)
                {
                    if (curr->state_ == _task_dead)
                    {
                        if (!curr->is_being_reaped_)
                            dead_match = curr;
                    }
                    else
                    {
                        is_live = true;
                    }
                    break;
                }
                curr = curr->global_next_;
            } while (curr != task_queue__);
        }
        if (!is_live)
        {
            if (dead_match)
            {
                bool is_still_running = false;
                int total_cpus = smp__fetch_total_cpus();
                for (int c = 0; c < total_cpus; c++)
                {
                    struct per_cpu *cpu = smp__fetch_cpu(c);
                    if (cpu && cpu->run_task_ == dead_match)
                    {
                        is_still_running = true;
                        break;
                    }
                }
                if (is_still_running)
                {
                    int child_cpu = dead_match->assigned_cpu_;
                    spin_unlock_irqrestore(&global_task_lock__, flags);
                    smp__send_ipi(child_cpu, IPI_RESCHEDULE);
                    task__sleep(5);
                    continue;
                }
                dead_match->is_being_reaped_ = true;
                task__unlink_locked(dead_match);
                child_exit_code = dead_match->exit_code_ & 0xFF;
                spin_unlock_irqrestore(&global_task_lock__, flags);
                task__restore_fg_pid(prev_fg_pid, dead_match);
                rm_task_unlinked(dead_match);
                return (u64)child_exit_code;
            }
            spin_unlock_irqrestore(&global_task_lock__, flags);
            break;
        }
        wq__sleep_unlock(&waitpid_wq, &global_task_lock__, &flags);
        spin_unlock_irqrestore(&global_task_lock__, flags);
    }
    task__restore_fg_pid(prev_fg_pid, 0);
    return 0;
}
u64 sys_kill_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int pid = (int)arg1;
    int sig = (int)arg2;
    return (u64)task__send_sig_pid(pid, sig);
}
u64 sys_brk_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    u64 new_brk = arg1;
    if (!cur_task)
        return 0;
    irq_flags_t vm_flags = 0;
    if (cur_task->vm_)
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
    u64 cur_heap = task__heap_end(cur_task);
    if (new_brk == 0)
    {
        if (cur_task->vm_)
            spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        return cur_heap;
    }
    if (new_brk < USER_HEAP_BASE || new_brk > USER_MAX_HEAP)
    {
        if (cur_task->vm_)
            spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        return cur_heap;
    }
    u64 unmap_start = 0;
    u64 unmap_pages = 0;
    u64 cr3_val = cur_task->cr3_;
    if (new_brk < cur_heap && cr3_val)
    {
        u64 old_top = (cur_heap + 4095ULL) & ~4095ULL;
        u64 new_top = (new_brk + 4095ULL) & ~4095ULL;
        if (old_top > new_top)
        {
            unmap_start = new_top;
            unmap_pages = (old_top - new_top) / PAGE_SIZE;
        }
    }
    cur_task->heap_end_ = new_brk;
    if (cur_task->vm_)
        cur_task->vm_->heap_end_ = new_brk;
    if (cur_task->vm_)
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
    if (unmap_pages > 0)
        vmm__unmap_range((u64 *)cr3_val, unmap_start, unmap_pages);
    return new_brk;
}
u64 sys_getpid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    if (!cur_task)
        return 1;
    return (u64)(cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_);
}
u64 sys_waitpid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    i64 raw_pid = (i64)arg1;
    if (raw_pid <= -2147483648LL || raw_pid > 2147483647LL)
        return (u64)-err_inval;
    int target_pid = (int)raw_pid;
    int *user_status = (int *)arg2;
    int options = (int)arg3;
    if ((options & ~(WNOHANG | 2 | 8)) != 0)
        return (u64)-err_inval;
    if (!cur_task)
        return (u64)-err_child;
    if (user_status && (!is_user_ptr_valid(user_status, sizeof(int)) || (cur_task->is_ring3_ && !is_user_mem_ok((u64 *)cur_task->cr3_, (u64)user_status, sizeof(int), true))))
        return (u64)-err_fault;
    int prev_fg_pid = 0;
    {
        irq_flags_t fgf;
        spin_lock_irqsave(&global_task_lock__, &fgf);
        prev_fg_pid = fg_task__ ? fg_task__->pid_ : 0;
        spin_unlock_irqrestore(&global_task_lock__, fgf);
    }
    bool is_took_fg = false;
    while (1)
    {
        bool has_match = false;
        struct task *dead_child = 0;
        struct task *reap_nocld = 0;
        struct task *stopped_child = 0;
        struct task *cont_child = 0;
        struct task *live_target = 0;
        void (**cur_sh)(int) = task__sig_handlers(cur_task);
        int *cur_sf = task__sig_action_flags(cur_task);
        bool is_nocldwait = (cur_sh[17] == (void (*)(int))1) || ((cur_sf[17] & 0x00000002) != 0);
        irq_flags_t flags;
        spin_lock_irqsave(&global_task_lock__, &flags);
        int cur_tgid = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
        if (task_queue__)
        {
            struct task *curr = task_queue__;
            do
            {
                bool is_pid_ok = false;
                if (target_pid == -1)
                    is_pid_ok = (curr->ppid_ == cur_tgid);
                else if (target_pid == 0)
                    is_pid_ok = (curr->ppid_ == cur_tgid && curr->pgid_ == cur_task->pgid_);
                else if (target_pid < -1)
                    is_pid_ok = (curr->ppid_ == cur_tgid && curr->pgid_ == -target_pid);
                else
                    is_pid_ok = (curr->pid_ == target_pid && curr->ppid_ == cur_tgid);
                bool is_match = !curr->is_thread_ && is_pid_ok;
                if (is_match && curr != cur_task)
                {
                    if (curr->state_ == _task_dead && (curr->is_auto_reap_ || curr->is_being_reaped_))
                    {
                        curr = curr->global_next_;
                        continue;
                    }
                    if (is_nocldwait && curr->state_ == _task_dead)
                    {
                        curr->is_being_reaped_ = true;
                        task__unlink_locked(curr);
                        reap_nocld = curr;
                        break;
                    }
                    has_match = true;
                    if (!is_nocldwait && curr->state_ == _task_dead)
                    {
                        dead_child = curr;
                        dead_child->is_being_reaped_ = true;
                        break;
                    }
                    if ((options & 2) && curr->is_stopped_ && !curr->stop_reported_)
                    {
                        stopped_child = curr;
                        stopped_child->stop_reported_ = true;
                        break;
                    }
                    if ((options & 8) && !curr->is_stopped_ && curr->is_cont_pending_)
                    {
                        cont_child = curr;
                        cont_child->is_cont_pending_ = false;
                        break;
                    }
                    if (target_pid > 0)
                        live_target = curr;
                }
                curr = curr->global_next_;
            } while (curr != task_queue__);
        }
        if (reap_nocld)
        {
            spin_unlock_irqrestore(&global_task_lock__, flags);
            rm_task_unlinked(reap_nocld);
            continue;
        }
        if (stopped_child)
        {
            int child_pid = stopped_child->pid_;
            int st_val = ((stopped_child->stop_sig_ & 0xFF) << 8) | 0x7F;
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (user_status && uaccess__to_user(user_status, &st_val, sizeof(int)) != 0)
            {
                spin_lock_irqsave(&global_task_lock__, &flags);
                if (task_queue__)
                {
                    struct task *curr = task_queue__;
                    do
                    {
                        if (curr == stopped_child && curr->pid_ == child_pid)
                        {
                            curr->stop_reported_ = false;
                            break;
                        }
                        curr = curr->global_next_;
                    } while (curr != task_queue__);
                }
                spin_unlock_irqrestore(&global_task_lock__, flags);
                if (is_took_fg)
                    task__restore_fg_pid(prev_fg_pid, 0);
                return (u64)-err_fault;
            }
            if (is_took_fg)
                task__restore_fg_pid(prev_fg_pid, stopped_child);
            return (u64)child_pid;
        }
        if (cont_child)
        {
            int child_pid = cont_child->pid_;
            int st_val = 0xffff;
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (user_status && uaccess__to_user(user_status, &st_val, sizeof(int)) != 0)
            {
                spin_lock_irqsave(&global_task_lock__, &flags);
                if (task_queue__)
                {
                    struct task *curr = task_queue__;
                    do
                    {
                        if (curr == cont_child && curr->pid_ == child_pid)
                        {
                            curr->is_cont_pending_ = true;
                            break;
                        }
                        curr = curr->global_next_;
                    } while (curr != task_queue__);
                }
                spin_unlock_irqrestore(&global_task_lock__, flags);
                if (is_took_fg)
                    task__restore_fg_pid(prev_fg_pid, 0);
                return (u64)-err_fault;
            }
            if (is_took_fg)
                task__restore_fg_pid(prev_fg_pid, 0);
            return (u64)child_pid;
        }
        if (dead_child)
        {
            int child_pid = dead_child->pid_;
            int child_exit_code = dead_child->exit_code_ & 0xFF;
            int st_val = dead_child->exit_signal_ ? (dead_child->exit_signal_ & 0x7F) : (child_exit_code << 8);
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (user_status && uaccess__to_user(user_status, &st_val, sizeof(int)) != 0)
            {
                spin_lock_irqsave(&global_task_lock__, &flags);
                if (task_queue__)
                {
                    struct task *curr = task_queue__;
                    do
                    {
                        if (curr == dead_child && curr->pid_ == child_pid)
                        {
                            curr->is_being_reaped_ = false;
                            break;
                        }
                        curr = curr->global_next_;
                    } while (curr != task_queue__);
                }
                spin_unlock_irqrestore(&global_task_lock__, flags);
                if (is_took_fg)
                    task__restore_fg_pid(prev_fg_pid, 0);
                return (u64)-err_fault;
            }
            spin_lock_irqsave(&global_task_lock__, &flags);
            struct task *reap = 0;
            if (task_queue__)
            {
                struct task *curr = task_queue__;
                do
                {
                    if (curr == dead_child && curr->pid_ == child_pid && curr->state_ == _task_dead)
                    {
                        reap = curr;
                        task__unlink_locked(reap);
                        break;
                    }
                    curr = curr->global_next_;
                } while (curr != task_queue__);
            }
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (is_took_fg)
                task__restore_fg_pid(prev_fg_pid, reap);
            if (reap)
                rm_task_unlinked(reap);
            return (u64)child_pid;
        }
        if (!has_match)
        {
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (is_took_fg)
                task__restore_fg_pid(prev_fg_pid, 0);
            return (u64)-err_child;
        }
        if (options & WNOHANG)
        {
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (is_took_fg)
                task__restore_fg_pid(prev_fg_pid, 0);
            return 0;
        }
        if (!is_took_fg && live_target &&
            (!fg_task__ || fg_task__ == cur_task))
        {
            fg_task__ = live_target;
            is_took_fg = true;
        }
        if (task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (is_took_fg)
                task__restore_fg_pid(prev_fg_pid, 0);
            return (u64)-err_intr;
        }
        wq__sleep_unlock(&waitpid_wq, &global_task_lock__, &flags);
        spin_unlock_irqrestore(&global_task_lock__, flags);
    }
}
u64 sys_fork_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    if (!cur_task || !cur_task->is_ring3_)
        return (u64)-err_perm;
    struct task *child = (struct task *)malloc_kern(sizeof(struct task));
    if (!child)
        return (u64)-err_nomem;
    memset(child, 0, sizeof(struct task));
    child->pid_ = task__alloc_pid();
    child->tgid_ = child->pid_;
    child->is_thread_ = 0;
    child->ppid_ = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
    child->state_ = _task_running;
    child->is_ring3_ = 1;
    child->entry_ = cur_task->entry_;
    u64 cur_heap = task__heap_end(cur_task);
    u64 cur_mmap = task__mmap_end(cur_task);
    child->heap_end_ = cur_heap;
    child->mmap_end_ = cur_mmap;
    strncpy(child->cmdline_, cur_task->cmdline_, sizeof(child->cmdline_) - 1);
    strncpy(child->exe_path_, cur_task->exe_path_, sizeof(child->exe_path_) - 1);
    strncpy(child->cwd_, cur_task->cwd_, sizeof(child->cwd_) - 1);
    child->uid_ = cur_task->uid_;
    child->gid_ = cur_task->gid_;
    child->euid_ = cur_task->euid_;
    child->egid_ = cur_task->egid_;
    child->suid_ = cur_task->suid_;
    child->sgid_ = cur_task->sgid_;
    child->sid_ = cur_task->sid_;
    child->pgid_ = cur_task->pgid_;
    child->ctty_pty_id_ = cur_task->ctty_pty_id_;
    child->ngroups_ = cur_task->ngroups_;
    for (int gi = 0; gi < TASK_MAX_GROUPS; gi++)
        child->groups_[gi] = cur_task->groups_[gi];
    strncpy(child->root_dir_, cur_task->root_dir_, sizeof(child->root_dir_) - 1);
    child->root_dir_[sizeof(child->root_dir_) - 1] = '\0';
    strncpy(child->username_, cur_task->username_, 31);
    child->username_[31] = '\0';
    child->is_posix_allowed_ = cur_task->is_posix_allowed_;
    child->is_posix_oz_ = cur_task->is_posix_oz_;
    child->umask_ = cur_task->umask_;
    irq_flags_t fpu_flags = irq_save();
    fpu__save(cur_task->fpu_state_);
    {
        u32 fs_lo, fs_hi, gs_lo, gs_hi;
        __asm__ __volatile__("rdmsr" : "=a"(fs_lo), "=d"(fs_hi) : "c"(0xC0000100U));
        cur_task->user_fs_base_ = ((u64)fs_hi << 32) | fs_lo;
        __asm__ __volatile__("rdmsr" : "=a"(gs_lo), "=d"(gs_hi) : "c"(0xC0000102U));
        cur_task->user_gs_base_ = ((u64)gs_hi << 32) | gs_lo;
    }
    memcpy(child->fpu_state_, cur_task->fpu_state_, sizeof(child->fpu_state_));
    child->user_fs_base_ = cur_task->user_fs_base_;
    child->user_gs_base_ = cur_task->user_gs_base_;
    irq_restore(fpu_flags);
    irq_flags_t sig_flags = 0;
    if (cur_task->vm_)
        spin_lock_irqsave(&cur_task->vm_->sig_lock__, &sig_flags);
    void (**parent_sh)(int) = task__sig_handlers(cur_task);
    void (**parent_sr)(void) = task__sig_restorers(cur_task);
    u32 *parent_sm = task__sig_action_masks(cur_task);
    int *parent_sf = task__sig_action_flags(cur_task);
    for (int i = 0; i < 32; i++)
    {
        child->sig_handlers_[i] = parent_sh[i];
        child->sig_restorers_[i] = parent_sr[i];
        child->sig_action_masks_[i] = parent_sm[i];
        child->sig_action_flags_[i] = parent_sf[i];
    }
    if (cur_task->vm_)
        spin_unlock_irqrestore(&cur_task->vm_->sig_lock__, sig_flags);
    child->pending_signals_ = 0;
    child->blocked_signals_ = cur_task->blocked_signals_;
    child->is_pledge_active_ = cur_task->is_pledge_active_;
    child->pledge_flags_ = cur_task->pledge_flags_;
    child->has_exec_pledge_ = cur_task->has_exec_pledge_;
    child->exec_pledge_flags_ = cur_task->exec_pledge_flags_;
    child->unveil_paths_ = 0;
    struct task_vm *child_vm = task_vm__create(0, child->pid_, cur_heap, cur_mmap);
    if (!child_vm)
    {
        mfree_kern(child);
        return (u64)-err_nomem;
    }
    child->vm_ = child_vm;
    if (task__clone_unveil(child, cur_task) != 0)
    {
        task_vm__release(child);
        mfree_kern(child);
        return (u64)-err_nomem;
    }
    child->vm_ = 0;
    for (int i = 0; i < 32; i++)
    {
        child_vm->sig_handlers_[i] = child->sig_handlers_[i];
        child_vm->sig_restorers_[i] = child->sig_restorers_[i];
        child_vm->sig_action_masks_[i] = child->sig_action_masks_[i];
        child_vm->sig_action_flags_[i] = child->sig_action_flags_[i];
    }
    irq_flags_t vm_flags = 0;
    if (cur_task->vm_)
    {
        spin_lock_irqsave(&cur_task->vm_->vm_lock__, &vm_flags);
        cur_heap = cur_task->vm_->heap_end_;
        cur_mmap = cur_task->vm_->mmap_end_;
        child->heap_end_ = cur_heap;
        child->mmap_end_ = cur_mmap;
        child_vm->heap_end_ = cur_heap;
        child_vm->mmap_end_ = cur_mmap;
    }
    struct vfs_node **parent_fds = task__fds(cur_task);
    u8 *parent_fd_flags = task__fd_flags(cur_task);
    vfs__clone_fds(child_vm->fds_, child_vm->fd_flags_, parent_fds, parent_fd_flags);
    bool is_clone_oom = false;
    if (cur_task->vm_ && cur_task->vm_->handles_)
    {
        child_vm->handles_ = hnd__table_clone(cur_task->vm_->handles_);
        if (!child_vm->handles_)
            is_clone_oom = true;
    }
    if (!is_clone_oom && cur_task->vm_ && tin_mem__clone_vm(child_vm, cur_task->vm_) != 0)
        is_clone_oom = true;
    if (is_clone_oom)
    {
        if (cur_task->vm_)
            spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
        child->vm_ = child_vm;
        task_vm__release(child);
        if (child->unveil_paths_)
            sandbox__free_unveil_paths(child->unveil_paths_, child->unveil_count_);
        mfree_kern(child);
        return (u64)-err_nomem;
    }
    u64 parent_cr3 = cur_task->cr3_;
    child->cr3_ = (u64)mk_pml4_cow_no_flush((u64 *)parent_cr3);
    if (cur_task->vm_)
    {
        if (child->cr3_)
        {
            if (mmap__clone_shared_regions(child_vm, cur_task->vm_) != 0 || mmap__clone_vmas_locked(child_vm, cur_task->vm_) != 0)
                is_clone_oom = true;
        }
        spin_unlock_irqrestore(&cur_task->vm_->vm_lock__, vm_flags);
    }
    if (child->cr3_)
        smp__tlb_shootdown(parent_cr3, 0);
    child_vm->cr3_ = child->cr3_;
    child->vm_ = child_vm;
    if (!child->cr3_ || is_clone_oom)
    {
        task_vm__release(child);
        if (child->unveil_paths_)
            sandbox__free_unveil_paths(child->unveil_paths_, child->unveil_count_);
        mfree_kern(child);
        return (u64)-err_nomem;
    }
    u64 child_kstack_mem = (u64)malloc_kern(KSTACK_SIZE);
    if (!child_kstack_mem)
    {
        task_vm__release(child);
        if (child->unveil_paths_)
            sandbox__free_unveil_paths(child->unveil_paths_, child->unveil_count_);
        mfree_kern(child);
        return (u64)-err_nomem;
    }
    child->kernel_stack_ = child_kstack_mem + KSTACK_SIZE;
    child->stack_base_ = 0;
    u64 *parent_kstack = (u64 *)cur_task->kernel_stack_;
    u64 user_rsp = parent_kstack[-1];
    u64 user_rflags = (parent_kstack[-2] & ~0x77500ULL) | 0x202ULL;
    u64 user_rip = parent_kstack[-3];
    if (user_rip >= 0x8000000000ULL || user_rsp > 0x8000000000ULL)
    {
        task_vm__release(child);
        mfree_kern((void *)child_kstack_mem);
        if (child->unveil_paths_)
            sandbox__free_unveil_paths(child->unveil_paths_, child->unveil_count_);
        mfree_kern(child);
        return (u64)-err_fault;
    }
    u64 saved_rbx = parent_kstack[-5];
    u64 saved_rdx = parent_kstack[-6];
    u64 saved_rsi = parent_kstack[-7];
    u64 saved_rdi = parent_kstack[-8];
    u64 saved_rbp = parent_kstack[-9];
    u64 saved_r8 = parent_kstack[-10];
    u64 saved_r9 = parent_kstack[-11];
    u64 saved_r10 = parent_kstack[-12];
    u64 saved_r12 = parent_kstack[-13];
    u64 saved_r13 = parent_kstack[-14];
    u64 saved_r14 = parent_kstack[-15];
    u64 saved_r15 = parent_kstack[-16];
    u64 *sp = (u64 *)child->kernel_stack_;
    *(--sp) = 0x23;
    *(--sp) = user_rsp;
    *(--sp) = user_rflags;
    *(--sp) = 0x2B;
    *(--sp) = user_rip;
    *(--sp) = 0;
    *(--sp) = saved_rbx;
    *(--sp) = user_rip;
    *(--sp) = saved_rdx;
    *(--sp) = saved_rsi;
    *(--sp) = saved_rdi;
    *(--sp) = saved_rbp;
    *(--sp) = saved_r8;
    *(--sp) = saved_r9;
    *(--sp) = saved_r10;
    *(--sp) = user_rflags;
    *(--sp) = saved_r12;
    *(--sp) = saved_r13;
    *(--sp) = saved_r14;
    *(--sp) = saved_r15;
    child->rsp_ = (u64)sp;
    task__enq(child);
    return (u64)child->pid_;
}
static int execve_copy_strvec(const char *const *user_vec, int *out_count, char **out_vec, int max_vec, char *pool, int *pool_used, int pool_cap)
{
    *out_count = 0;
    if (!user_vec)
        return 0;
    for (int i = 0; i < max_vec; i++)
    {
        const char *user_str = 0;
        if (uaccess__from_user(&user_str, &user_vec[i], sizeof(const char *)) != 0)
            return -err_fault;
        if (!user_str)
            return 0;
        int rem = pool_cap - *pool_used;
        if (rem <= 1)
            return -err_2big;
        char *dst = pool + *pool_used;
        isize copied = uaccess__str_from_user(dst, user_str, (u64)rem);
        if (copied == -err_nametoolong)
            return -err_2big;
        if (copied < 0)
            return -err_fault;
        if (copied >= rem - 1)
            return -err_2big;
        int slen = (int)strlen(dst) + 1;
        out_vec[*out_count] = dst;
        (*out_count)++;
        *pool_used += slen;
    }
    return -err_2big;
}
u64 sys_execve_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (!cur_task || !cur_task->is_ring3_)
        return (u64)-err_perm;
    char *kpath = vfs__path_alloc();
    if (!kpath)
        return (u64)-err_nomem;
    isize plen = uaccess__str_from_user(kpath, (const char *)arg1, VFS_PATH_MAX);
    if (plen < 0)
    {
        vfs__path_free(kpath);
        return (u64)plen;
    }
    int uerr = -err_acces;
    if (!is_unveil_canon_ok(cur_task, kpath, true, UNVEIL_READ | UNVEIL_EXEC, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int pool_cap = 16384;
    int max_vec = 256;
    char *str_pool = 0;
    char **kargv = 0;
    char **kenvp = 0;
    int argc = 0;
    int envc = 0;
    int r2 = -err_nomem;
    for (int pass = 0; pass < 2; pass++)
    {
        str_pool = (char *)malloc_kern((usize)pool_cap);
        kargv = (char **)malloc_kern(sizeof(char *) * (usize)max_vec);
        kenvp = (char **)malloc_kern(sizeof(char *) * (usize)max_vec);
        if (!str_pool || !kargv || !kenvp)
        {
            if (str_pool)
                mfree_kern(str_pool);
            if (kargv)
                mfree_kern(kargv);
            if (kenvp)
                mfree_kern(kenvp);
            vfs__path_free(kpath);
            return (u64)-err_nomem;
        }
        argc = 0;
        envc = 0;
        int pool_used = 0;
        int r1 = execve_copy_strvec((const char *const *)arg2, &argc, kargv, max_vec, str_pool, &pool_used, pool_cap);
        r2 = (r1 == 0) ? execve_copy_strvec((const char *const *)arg3, &envc, kenvp, max_vec, str_pool, &pool_used, pool_cap) : r1;
        if (r2 == -err_2big && pass == 0)
        {
            mfree_kern(str_pool);
            mfree_kern(kargv);
            mfree_kern(kenvp);
            str_pool = 0;
            kargv = 0;
            kenvp = 0;
            pool_cap = EXECVE_ARG_MAX_BYTES;
            max_vec = EXECVE_MAX_VEC;
            continue;
        }
        break;
    }
    if (r2 < 0 || argc <= 0)
    {
        mfree_kern(str_pool);
        mfree_kern(kargv);
        mfree_kern(kenvp);
        vfs__path_free(kpath);
        return (u64)(r2 < 0 ? r2 : -err_inval);
    }
    char flat_cmdline[1024];
    int fi = 0;
    for (int i = 0; i < argc && fi < (int)sizeof(flat_cmdline) - 1; i++)
    {
        if (i > 0 && fi < (int)sizeof(flat_cmdline) - 1)
            flat_cmdline[fi++] = ' ';
        const char *s = kargv[i];
        bool has_space = false;
        for (int k = 0; s[k]; k++)
        {
            if (s[k] == ' ')
            {
                has_space = true;
                break;
            }
        }
        if (has_space && fi < (int)sizeof(flat_cmdline) - 1)
            flat_cmdline[fi++] = '"';
        for (int k = 0; s[k] && fi < (int)sizeof(flat_cmdline) - 2; k++)
            flat_cmdline[fi++] = s[k];
        if (has_space && fi < (int)sizeof(flat_cmdline) - 1)
            flat_cmdline[fi++] = '"';
    }
    flat_cmdline[fi] = '\0';
    int res = elf__execve_cur(kpath, argc, kargv, envc, kenvp, flat_cmdline);
    vfs__path_free(kpath);
    mfree_kern(str_pool);
    mfree_kern(kargv);
    mfree_kern(kenvp);
    return (u64)res;
}
u64 sys_thread_create_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->vm_ || !cur_task->cr3_)
        return (u64)-err_perm;
    task__reap_dead_threads();
    struct sys_thread_args kargs;
    if (!arg1 || uaccess__from_user(&kargs, (const void *)arg1, sizeof(kargs)) != 0)
        return (u64)-err_fault;
    if (kargs.entry_ < 0x400000000ULL || kargs.entry_ >= 0x8000000000ULL || kargs.stack_top_ < 0x400001000ULL || kargs.stack_top_ > 0x8000000000ULL || (kargs.tls_base_ != 0 && (kargs.tls_base_ < 0x400000000ULL || kargs.tls_base_ >= 0x8000000000ULL)))
        return (u64)-err_inval;
    if (kargs.tid_futex_)
    {
        if (((u64)kargs.tid_futex_ & 3ULL) != 0 || (u64)kargs.tid_futex_ < 0x400000000ULL || (u64)kargs.tid_futex_ > 0x8000000000ULL - sizeof(int))
            return (u64)-err_fault;
    }
    u64 user_rsp = (kargs.stack_top_ & ~0xFULL) - 8ULL;
    u64 zero_ret = 0;
    if (uaccess__to_user((void *)user_rsp, &zero_ret, sizeof(zero_ret)) != 0)
        return (u64)-err_fault;
    struct task *th = (struct task *)malloc_kern(sizeof(struct task));
    if (!th)
        return (u64)-err_nomem;
    memset(th, 0, sizeof(struct task));
    th->pid_ = task__alloc_pid();
    th->tgid_ = cur_task->tgid_;
    th->ppid_ = cur_task->ppid_;
    th->is_thread_ = 1;
    th->is_ring3_ = 1;
    th->state_ = _task_running;
    th->entry_ = (void (*)(void))kargs.entry_;
    th->vm_ = cur_task->vm_;
    __sync_add_and_fetch(&cur_task->vm_->refcount_, 1);
    th->cr3_ = cur_task->vm_->cr3_;
    th->heap_end_ = cur_task->vm_->heap_end_;
    th->mmap_end_ = cur_task->vm_->mmap_end_;
    th->clear_tid_ptr_ = (u64)kargs.tid_futex_;
    strncpy(th->cmdline_, cur_task->cmdline_, sizeof(th->cmdline_) - 1);
    strncpy(th->exe_path_, cur_task->exe_path_, sizeof(th->exe_path_) - 1);
    strncpy(th->cwd_, cur_task->cwd_, sizeof(th->cwd_) - 1);
    th->uid_ = cur_task->uid_;
    th->gid_ = cur_task->gid_;
    th->euid_ = cur_task->euid_;
    th->egid_ = cur_task->egid_;
    th->suid_ = cur_task->suid_;
    th->sgid_ = cur_task->sgid_;
    th->sid_ = cur_task->sid_;
    th->pgid_ = cur_task->pgid_;
    th->ctty_pty_id_ = cur_task->ctty_pty_id_;
    th->ngroups_ = cur_task->ngroups_;
    for (int gi = 0; gi < TASK_MAX_GROUPS; gi++)
        th->groups_[gi] = cur_task->groups_[gi];
    strncpy(th->root_dir_, cur_task->root_dir_, sizeof(th->root_dir_) - 1);
    th->root_dir_[sizeof(th->root_dir_) - 1] = '\0';
    strncpy(th->username_, cur_task->username_, 31);
    th->username_[31] = '\0';
    th->is_posix_allowed_ = cur_task->is_posix_allowed_;
    th->is_posix_oz_ = cur_task->is_posix_oz_;
    th->umask_ = cur_task->umask_;
    fpu__init_task(th->fpu_state_);
    th->user_fs_base_ = kargs.tls_base_;
    th->user_gs_base_ = 0;
    th->blocked_signals_ = cur_task->blocked_signals_;
    th->is_pledge_active_ = cur_task->is_pledge_active_;
    th->pledge_flags_ = cur_task->pledge_flags_;
    th->has_exec_pledge_ = cur_task->has_exec_pledge_;
    th->exec_pledge_flags_ = cur_task->exec_pledge_flags_;
    th->is_unveil_active_ = cur_task->is_unveil_active_;
    th->is_unveil_locked_ = cur_task->is_unveil_locked_;
    th->unveil_paths_ = 0;
    u64 th_kstack_mem = (u64)malloc_kern(KSTACK_SIZE);
    if (!th_kstack_mem)
    {
        task_vm__release(th);
        mfree_kern(th);
        return (u64)-err_nomem;
    }
    th->kernel_stack_ = th_kstack_mem + KSTACK_SIZE;
    th->stack_base_ = 0;
    if (kargs.tid_futex_)
    {
        int tid_val = th->pid_;
        if (uaccess__to_user(kargs.tid_futex_, &tid_val, sizeof(int)) != 0)
        {
            task_vm__release(th);
            mfree_kern((void *)th_kstack_mem);
            mfree_kern(th);
            return (u64)-err_fault;
        }
    }
    u64 *sp = (u64 *)th->kernel_stack_;
    *(--sp) = 0x23;
    *(--sp) = user_rsp;
    *(--sp) = 0x202ULL;
    *(--sp) = 0x2B;
    *(--sp) = kargs.entry_;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = kargs.arg_;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    *(--sp) = 0;
    th->rsp_ = (u64)sp;
    if (task__enq_thread_synced(th, cur_task) != 0)
    {
        task_vm__release(th);
        mfree_kern((void *)th_kstack_mem);
        mfree_kern(th);
        return (u64)-err_again;
    }
    return (u64)th->pid_;
}
u64 sys_thread_exit_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (cur_task && cur_task->tgid_ && cur_task->pid_ != cur_task->tgid_)
        cur_task->is_thread_ = 1;
    task__terminate_cur((int)arg1, 0);
    return 0;
}
u64 sys_futex_handler(u64 arg1, u64 arg2, u64 arg3)
{
    u64 uaddr = arg1;
    int op = (int)(arg2 & 0xFFFFFFFFU);
    i32 val = (i32)(arg2 >> 32);
    if (op == FUTEX_WAIT)
        return (u64)futex__wait(uaddr, val, arg3);
    if (op == FUTEX_WAKE)
        return (u64)futex__wake(uaddr, val);
    return (u64)-err_inval;
}
u64 sys_gettid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return cur_task ? (u64)cur_task->pid_ : 1;
}
u64 sys_set_tls_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task || !cur_task->is_ring3_)
        return (u64)-err_perm;
    if ((i64)arg1 == -1)
        return cur_task->user_fs_base_;
    if (arg1 != 0 && (arg1 < 0x400000000ULL || arg1 >= 0x8000000000ULL))
        return (u64)-err_inval;
    irq_flags_t tf = irq_save();
    cur_task->user_fs_base_ = arg1;
    u32 lo = (u32)(arg1 & 0xFFFFFFFFU);
    u32 hi = (u32)(arg1 >> 32);
    __asm__ __volatile__("wrmsr" : : "c"(0xC0000100U), "a"(lo), "d"(hi));
    irq_restore(tf);
    return 0;
}

// end