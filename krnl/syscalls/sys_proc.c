// sys_proc.c
// last updated: 17/11/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "security/sandbox.h"
#include "core/lock.h"
#include "core/task.h"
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
#define USER_MAX_HEAP (USER_HEAP_BASE + 512ULL * 1024ULL * 1024ULL)
#define WNOHANG 1
#define EXECVE_ARG_MAX_BYTES 65536
#define EXECVE_MAX_VEC 256
u64 sys_exit_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (cur_task)
    {
        for (int i = 0; i < MAX_FD; i++)
        {
            if (cur_task->fds_[i])
            {
                struct vfs_node *node = cur_task->fds_[i];
                cur_task->fds_[i] = 0;
                if (__sync_sub_and_fetch(&node->refcount_, 1) <= 0)
                {
                    if (node->close_)
                    {
                        vfs_close_fn cl = node->close_;
                        node->close_ = 0;
                        cl(node);
                    }
                    mfree_kern(node);
                }
            }
        }
        vmm__set_pml4(kern_pml4__);
        if (fg_task__ == cur_task)
            fg_task__ = 0;
        if (kbd_wait_task__ == cur_task)
            kbd_wait_task__ = 0;
        loop__cleanup_task(cur_task->pid_);
        struct task *parent = 0;
        irq_flags_t pflags;
        spin_lock_irqsave(&global_task_lock__, &pflags);
        cur_task->exit_code_ = (int)arg1;
        cur_task->exit_signal_ = 0;
        cur_task->state_ = _task_dead;
        if (task_queue__)
        {
            struct task *curr = task_queue__;
            do
            {
                if (curr->ppid_ == cur_task->pid_)
                    curr->ppid_ = 1;
                if (cur_task->ppid_ > 0 && curr->pid_ == cur_task->ppid_)
                    parent = curr;
                curr = curr->global_next_;
            } while (curr != task_queue__);
        }
        spin_unlock_irqrestore(&global_task_lock__, pflags);
        if (parent && parent != cur_task)
            task__send_sig(parent, 17);
        wq__wake_all(&waitpid_wq);
        task__unblock_all();
    }
    else
    {
        vmm__set_pml4(kern_pml4__);
        wq__wake_all(&waitpid_wq);
        task__unblock_all();
    }
    smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
    while (1)
        __asm__ __volatile__("sti\n\thlt\n\tcli");
    return 0;
}
u64 sys_exec_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    char kargs[1024];
    if (arg2)
    {
        if (uaccess__str_from_user(kargs, (const char *)arg2, sizeof(kargs)) < 0)
            return (u64)-err_fault;
    }
    else
    {
        kargs[0] = '\0';
    }
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_READ | UNVEIL_EXEC))
        return (u64)-err_acces;
    struct task *child = elf__load_exec(kpath, kargs);
    if (!child)
        return (u64)-err_noexec;
    if (arg3 == 1)
        return (u64)child->pid_;
    struct task *prev_fg = fg_task__;
    fg_task__ = child;
    while (1)
    {
        bool is_found = false;
        irq_flags_t flags = irq_save();
        if (task_queue__)
        {
            struct task *curr = task_queue__;
            do
            {
                if (curr == child && curr->state_ != _task_dead)
                    is_found = true;
                curr = curr->global_next_;
            } while (curr != task_queue__ && !is_found);
        }
        irq_restore(flags);
        if (!is_found)
        {
            bool is_still_running = false;
            int total_cpus = smp__fetch_total_cpus();
            for (int c = 0; c < total_cpus; c++)
            {
                struct per_cpu *cpu = smp__fetch_cpu(c);
                if (cpu && cpu->run_task_ == child)
                {
                    is_still_running = true;
                    break;
                }
            }
            if (is_still_running)
            {
                smp__send_ipi(child->assigned_cpu_, IPI_RESCHEDULE);
                task__sleep(5);
                continue;
            }
            break;
        }
        task__block();
        __asm__ __volatile__("sti");
    }
    fg_task__ = prev_fg;
    int child_exit_code = child->exit_code_ & 0xFF;
    rm_task(child);
    return (u64)child_exit_code;
}
u64 sys_kill_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int pid = (int)arg1;
    int sig = (int)arg2;
    if (sig == 0)
        sig = 15;
    return (u64)task__send_sig_pid(pid, sig);
}
u64 sys_brk_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    u64 new_brk = arg1;
    if (!cur_task)
        return 0;
    if (new_brk == 0)
        return cur_task->heap_end_;
    if (new_brk < USER_HEAP_BASE || new_brk > USER_MAX_HEAP)
        return cur_task->heap_end_;
    cur_task->heap_end_ = new_brk;
    return new_brk;
}
u64 sys_getpid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return cur_task ? (u64)cur_task->pid_ : 1;
}
u64 sys_waitpid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int target_pid = (int)arg1;
    int *user_status = (int *)arg2;
    int options = (int)arg3;
    if (!cur_task)
        return (u64)-err_child;
    if (user_status && !is_user_ptr_valid(user_status, sizeof(int)))
        return (u64)-err_fault;
    struct task *prev_fg = fg_task__;
    bool is_took_fg = false;
    while (1)
    {
        bool has_match = false;
        struct task *dead_child = 0;
        struct task *live_target = 0;
        irq_flags_t flags;
        spin_lock_irqsave(&global_task_lock__, &flags);
        if (task_queue__)
        {
            struct task *curr = task_queue__;
            do
            {
                bool is_match = (target_pid == -1) ? (curr->ppid_ == cur_task->pid_) : (curr->pid_ == target_pid && curr->ppid_ == cur_task->pid_);
                if (is_match && curr != cur_task)
                {
                    has_match = true;
                    if (curr->state_ == _task_dead)
                    {
                        dead_child = curr;
                        break;
                    }
                    if (target_pid > 0)
                        live_target = curr;
                }
                curr = curr->global_next_;
            } while (curr != task_queue__);
        }
        if (dead_child)
        {
            spin_unlock_irqrestore(&global_task_lock__, flags);
            bool is_still_running = false;
            int total_cpus = smp__fetch_total_cpus();
            for (int c = 0; c < total_cpus; c++)
            {
                struct per_cpu *cpu = smp__fetch_cpu(c);
                if (cpu && cpu->run_task_ == dead_child)
                {
                    is_still_running = true;
                    break;
                }
            }
            if (is_still_running)
            {
                smp__send_ipi(dead_child->assigned_cpu_, IPI_RESCHEDULE);
                task__sleep(1);
                continue;
            }
            if (is_took_fg)
                fg_task__ = (prev_fg && prev_fg != dead_child) ? prev_fg : 0;
            int child_pid = dead_child->pid_;
            int child_exit_code = dead_child->exit_code_ & 0xFF;
            if (user_status)
            {
                int st_val = dead_child->exit_signal_ ? (dead_child->exit_signal_ & 0x7F) : (child_exit_code << 8);
                if (uaccess__to_user(user_status, &st_val, sizeof(int)) != 0)
                {
                    rm_task(dead_child);
                    return (u64)-err_fault;
                }
            }
            rm_task(dead_child);
            return (u64)child_pid;
        }
        if (!has_match)
        {
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (is_took_fg)
                fg_task__ = prev_fg;
            return (u64)-err_child;
        }
        if (options & WNOHANG)
        {
            spin_unlock_irqrestore(&global_task_lock__, flags);
            if (is_took_fg)
                fg_task__ = prev_fg;
            return 0;
        }
        if (!is_took_fg && live_target &&
            (!fg_task__ || fg_task__ == cur_task))
        {
            fg_task__ = live_target;
            is_took_fg = true;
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
    child->ppid_ = cur_task->pid_;
    child->state_ = _task_running;
    child->is_ring3_ = 1;
    child->entry_ = cur_task->entry_;
    child->heap_end_ = cur_task->heap_end_;
    child->mmap_end_ = cur_task->mmap_end_;
    strncpy(child->cmdline_, cur_task->cmdline_, sizeof(child->cmdline_) - 1);
    strncpy(child->cwd_, cur_task->cwd_, sizeof(child->cwd_) - 1);
    child->uid_ = cur_task->uid_;
    child->gid_ = cur_task->gid_;
    child->euid_ = cur_task->euid_;
    child->egid_ = cur_task->egid_;
    child->suid_ = cur_task->suid_;
    child->sgid_ = cur_task->sgid_;
    child->sid_ = cur_task->sid_;
    child->pgid_ = cur_task->pgid_;
    child->ngroups_ = cur_task->ngroups_;
    for (int gi = 0; gi < 16; gi++)
        child->groups_[gi] = cur_task->groups_[gi];
    strncpy(child->root_dir_, cur_task->root_dir_, 255);
    child->root_dir_[255] = '\0';
    strncpy(child->username_, cur_task->username_, 31);
    child->username_[31] = '\0';
    child->is_posix_allowed_ = cur_task->is_posix_allowed_;
    child->umask_ = cur_task->umask_;
    memcpy(child->fpu_state_, cur_task->fpu_state_, sizeof(child->fpu_state_));
    child->user_fs_base_ = cur_task->user_fs_base_;
    child->user_gs_base_ = cur_task->user_gs_base_;
    for (int i = 0; i < 32; i++)
    {
        child->sig_handlers_[i] = cur_task->sig_handlers_[i];
        child->sig_restorers_[i] = cur_task->sig_restorers_[i];
        child->sig_action_masks_[i] = cur_task->sig_action_masks_[i];
        child->sig_action_flags_[i] = cur_task->sig_action_flags_[i];
    }
    child->pending_signals_ = 0;
    child->blocked_signals_ = cur_task->blocked_signals_;
    child->is_pledge_active_ = cur_task->is_pledge_active_;
    child->pledge_flags_ = cur_task->pledge_flags_;
    child->is_unveil_active_ = cur_task->is_unveil_active_;
    child->is_unveil_locked_ = cur_task->is_unveil_locked_;
    child->unveil_count_ = cur_task->unveil_count_;
    child->unveil_paths_ = 0;
    if (cur_task->unveil_paths_)
    {
        child->unveil_paths_ = (char (*)[256])malloc_kern(16 * 256);
        if (!child->unveil_paths_)
        {
            mfree_kern(child);
            return (u64)-err_nomem;
        }
        for (int i = 0; i < 16; i++)
        {
            strncpy(child->unveil_paths_[i], cur_task->unveil_paths_[i], 255);
            child->unveil_paths_[i][255] = '\0';
            child->unveil_perms_[i] = cur_task->unveil_perms_[i];
        }
    }
    else
    {
        for (int i = 0; i < 16; i++)
            child->unveil_perms_[i] = cur_task->unveil_perms_[i];
    }
    for (int i = 0; i < MAX_FD; i++)
    {
        child->fds_[i] = cur_task->fds_[i];
        child->fd_flags_[i] = cur_task->fd_flags_[i];
        if (child->fds_[i])
            __sync_add_and_fetch(&child->fds_[i]->refcount_, 1);
    }
    child->cr3_ = (u64)mk_pml4_cow((u64 *)cur_task->cr3_);
    if (!child->cr3_)
    {
        for (int i = 0; i < MAX_FD; i++)
        {
            if (child->fds_[i])
                __sync_sub_and_fetch(&child->fds_[i]->refcount_, 1);
        }
        if (child->unveil_paths_)
            mfree_kern(child->unveil_paths_);
        mfree_kern(child);
        return (u64)-err_nomem;
    }
    u64 child_kstack_mem = (u64)malloc_kern(KSTACK_SIZE);
    if (!child_kstack_mem)
    {
        for (int i = 0; i < MAX_FD; i++)
        {
            if (child->fds_[i])
                __sync_sub_and_fetch(&child->fds_[i]->refcount_, 1);
        }
        rm_pml4((u64 *)child->cr3_);
        if (child->unveil_paths_)
            mfree_kern(child->unveil_paths_);
        mfree_kern(child);
        return (u64)-err_nomem;
    }
    child->kernel_stack_ = child_kstack_mem + KSTACK_SIZE;
    child->stack_base_ = 0;
    u64 *parent_kstack = (u64 *)cur_task->kernel_stack_;
    u64 user_rsp = parent_kstack[-1];
    u64 user_rflags = parent_kstack[-2];
    u64 user_rip = parent_kstack[-3];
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
static int execve_copy_strvec(const char *const *user_vec, int *out_count, char **out_vec, char *pool, int *pool_used, int pool_cap)
{
    *out_count = 0;
    if (!user_vec)
        return 0;
    for (int i = 0; i < EXECVE_MAX_VEC; i++)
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
    char kpath[256];
    if (uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath)) < 0)
        return (u64)-err_fault;
    if (!is_unveil_ok(cur_task, kpath, UNVEIL_READ | UNVEIL_EXEC))
        return (u64)-err_acces;
    char *str_pool = (char *)malloc_kern(EXECVE_ARG_MAX_BYTES);
    char **kargv = (char **)malloc_kern(sizeof(char *) * EXECVE_MAX_VEC);
    char **kenvp = (char **)malloc_kern(sizeof(char *) * EXECVE_MAX_VEC);
    if (!str_pool || !kargv || !kenvp)
    {
        if (str_pool)
            mfree_kern(str_pool);
        if (kargv)
            mfree_kern(kargv);
        if (kenvp)
            mfree_kern(kenvp);
        return (u64)-err_nomem;
    }
    int argc = 0;
    int envc = 0;
    int pool_used = 0;
    int r1 = execve_copy_strvec((const char *const *)arg2, &argc, kargv, str_pool, &pool_used, EXECVE_ARG_MAX_BYTES);
    int r2 = (r1 == 0) ? execve_copy_strvec((const char *const *)arg3, &envc, kenvp, str_pool, &pool_used, EXECVE_ARG_MAX_BYTES) : r1;
    if (r2 < 0 || argc <= 0)
    {
        mfree_kern(str_pool);
        mfree_kern(kargv);
        mfree_kern(kenvp);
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
    mfree_kern(str_pool);
    mfree_kern(kargv);
    mfree_kern(kenvp);
    return (u64)res;
}

// end