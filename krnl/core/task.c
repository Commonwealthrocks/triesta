// task.c
// last updated: 27/12/2026
#include "core/task_internal.h"
#include "core/futex.h"
#include "security/sandbox.h"
#include "tin/tin_obj.h"
#include "mm/heap.h"
#include "mm/vmm.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/wait.h"
#include "drivers/loop.h"
#include "core/gdt.h"
#include "dlib/string.h"
#include "fs/vfs.h"
#include "fs/flock.h"
#include "core/serial.h"
#include "arch/cpu.h"
#include "posix/errno.h"
#include "security/sandbox.h"
#include "syscalls/uaccess.h"
extern volatile u64 timer_ticks__;
u64 cur_kern_stack__ = 0;
struct task *fg_task__ = 0;
struct task *task_queue__ = 0;
struct task *kbd_wait_task__ = 0;
smp_spinlock_t global_task_lock__ = SMP_SPINLOCK_INIT;
static i32 next_pid__ = 1;
int task__alloc_pid(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    int pid = next_pid__++;
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return pid;
}
void task__enq(struct task *new_task)
{
    if (!new_task)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (!task_queue__)
    {
        task_queue__ = new_task;
        new_task->global_next_ = new_task;
    }
    else
    {
        struct task *last = task_queue__;
        while (last->global_next_ != task_queue__)
            last = last->global_next_;
        last->global_next_ = new_task;
        new_task->global_next_ = task_queue__;
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    int best_cpu = 0;
    int min_tasks = 999999;
    int total_online = smp__fetch_online_cpus();
    for (int i = 0; i < total_online; i++)
    {
        struct per_cpu *cpu = smp__fetch_cpu(i);
        if (cpu && cpu->is_online_ && cpu->task_cnt_ < min_tasks)
        {
            min_tasks = cpu->task_cnt_;
            best_cpu = i;
        }
    }
    struct per_cpu *target_cpu = smp__fetch_cpu(best_cpu);
    if (!target_cpu)
        target_cpu = smp__fetch_cpu(0);
    new_task->assigned_cpu_ = best_cpu;
    spin_lock_irqsave(&target_cpu->queue_lock__, &flags);
    if (!target_cpu->run_queue_)
    {
        target_cpu->run_queue_ = new_task;
        new_task->next_ = new_task;
        new_task->rq_prev_ = new_task;
    }
    else
    {
        struct task *head = target_cpu->run_queue_;
        struct task *tail = head->rq_prev_;
        tail->next_ = new_task;
        new_task->rq_prev_ = tail;
        new_task->next_ = head;
        head->rq_prev_ = new_task;
    }
    target_cpu->task_cnt_++;
    spin_unlock_irqrestore(&target_cpu->queue_lock__, flags);
    if (is_sched_ready__ && best_cpu != smp__fetch_cpu_id())
        smp__send_ipi(best_cpu, IPI_RESCHEDULE);
}
static void task__entry_trampoline(void)
{
    if (cur_task && cur_task->entry_)
        cur_task->entry_();
    __asm__ __volatile__("cli");
    while (1)
        __asm__ __volatile__("hlt");
}
struct task *mk_task(void (*entry_point)(), int is_ring3, u64 custom_stack, u64 cr3)
{
    irq_flags_t flags = irq_save();
    struct task *new_task = (struct task *)malloc_kern(sizeof(struct task));
    if (!new_task)
    {
        irq_restore(flags);
        return 0;
    }
    if ((u64)new_task & 1)
    {
        serial__puts("FATAL ERROR: malloc_kern returned odd ptr: ");
        serial__put_hex((u64)new_task);
        serial__puts("\n");
    }
    memset(new_task, 0, sizeof(struct task));
    new_task->entry_ = entry_point;
    new_task->state_ = _task_running;
    new_task->pid_ = task__alloc_pid();
    new_task->tgid_ = new_task->pid_;
    new_task->is_thread_ = 0;
    new_task->ppid_ = cur_task ? cur_task->pid_ : 0;
    fpu__init_task(new_task->fpu_state_);
    u64 kstack_mem = (u64)malloc_kern(KSTACK_SIZE);
    if (!kstack_mem)
    {
        mfree_kern(new_task);
        irq_restore(flags);
        return 0;
    }
    new_task->kernel_stack_ = kstack_mem + KSTACK_SIZE;
    u64 *sp;
    if (is_ring3)
    {
        sp = (u64 *)new_task->kernel_stack_;
    }
    else
    {
        if (custom_stack == 0)
        {
            u64 stack_mem = (u64)malloc_kern(KSTACK_SIZE);
            if (!stack_mem)
            {
                mfree_kern((void *)kstack_mem);
                mfree_kern(new_task);
                irq_restore(flags);
                return 0;
            }
            new_task->stack_base_ = stack_mem;
            sp = (u64 *)(stack_mem + KSTACK_SIZE);
        }
        else
        {
            new_task->stack_base_ = 0;
            sp = (u64 *)custom_stack;
        }
    }
    sp = (u64 *)((u64)sp & ~0xFULL);
    if (is_ring3)
    {
        *(--sp) = 0x23;
        *(--sp) = custom_stack;
    }
    else
    {
        *(--sp) = 0x10;
        u64 dummy_rsp = (u64)sp;
        *(--sp) = dummy_rsp;
    }
    *(--sp) = 0x202;
    if (is_ring3)
    {
        *(--sp) = 0x2B;
        *(--sp) = (u64)entry_point;
    }
    else
    {
        *(--sp) = 0x08;
        *(--sp) = (u64)task__entry_trampoline;
    }
    for (int i = 0; i < 15; i++)
        *(--sp) = 0;
    new_task->rsp_ = (u64)sp;
    new_task->is_ring3_ = is_ring3;
    new_task->cr3_ = cr3;
    new_task->heap_end_ = 0;
    new_task->mmap_end_ = 0x1000000000ULL;
    new_task->pending_signals_ = 0;
    new_task->blocked_signals_ = 0;
    new_task->syscall_frame_ = 0;
    for (int i = 0; i < 32; i++)
    {
        new_task->sig_handlers_[i] = 0;
        new_task->sig_restorers_[i] = 0;
    }
    if (is_ring3)
    {
        new_task->uid_ = 1000;
        new_task->gid_ = 1000;
        new_task->euid_ = 1000;
        new_task->egid_ = 1000;
        new_task->suid_ = 1000;
        new_task->sgid_ = 1000;
        new_task->sid_ = cur_task ? cur_task->sid_ : new_task->pid_;
        new_task->pgid_ = cur_task ? cur_task->pgid_ : new_task->pid_;
        new_task->ctty_pty_id_ = cur_task ? cur_task->ctty_pty_id_ : -1;
        strncpy(new_task->username_, "user", 31);
        new_task->username_[31] = '\0';
    }
    else
    {
        new_task->uid_ = 0;
        new_task->gid_ = 0;
        new_task->euid_ = 0;
        new_task->egid_ = 0;
        new_task->suid_ = 0;
        new_task->sgid_ = 0;
        new_task->sid_ = 0;
        new_task->pgid_ = 0;
        new_task->ctty_pty_id_ = cur_task ? cur_task->ctty_pty_id_ : -1;
        strncpy(new_task->username_, "root", 31);
        new_task->username_[31] = '\0';
    }
    new_task->is_posix_allowed_ = (!is_ring3 || new_task->euid_ == 0) ? 1 : 0;
    new_task->is_posix_oz_ = 0;
    new_task->umask_ = cur_task ? (cur_task->umask_ & 0777U) : 022U;
    irq_restore(flags);
    return new_task;
}
struct task *mk_kthread(void (*entry_point)(), const char *name)
{
    u64 *pml4 = kern_pml4__ ? kern_pml4__ : vmm__fetch_pml4();
    struct task *t = mk_task(entry_point, 0, 0, (u64)pml4);
    if (t)
    {
        if (name)
        {
            strncpy(t->cmdline_, name, sizeof(t->cmdline_) - 1);
            t->cmdline_[sizeof(t->cmdline_) - 1] = '\0';
        }
        else
        {
            strcpy(t->cmdline_, "[kthread]");
        }
        t->ppid_ = 0;
        t->uid_ = 0;
        t->gid_ = 0;
        t->euid_ = 0;
        t->suid_ = 0;
        strcpy(t->username_, "root");
        strcpy(t->cwd_, "/");
        t->is_posix_allowed_ = 1;
        task__enq(t);
    }
    return t;
}
// locked: caller holds global_task_lock__ ->
void task__unlink_locked(struct task *t)
{
    if (!t || !task_queue__)
        return;
    if (t == t->global_next_)
    {
        if (task_queue__ == t)
            task_queue__ = 0;
    }
    else
    {
        struct task *curr = task_queue__;
        while (curr->global_next_ != t)
        {
            curr = curr->global_next_;
            if (curr == task_queue__)
                break;
        }
        if (curr->global_next_ == t)
        {
            curr->global_next_ = t->global_next_;
            if (task_queue__ == t)
                task_queue__ = t->global_next_;
        }
    }
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->ppid_ == t->pid_)
                curr->ppid_ = 1;
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    t->global_next_ = t;
}
static void close_fd_array(struct vfs_node **fds, u8 *fd_flags)
{
    if (!fds)
        return;
    for (int i = 0; i < MAX_FD; i++)
    {
        if (fds[i])
        {
            struct vfs_node *node = fds[i];
            fds[i] = 0;
            if (fd_flags)
                fd_flags[i] = 0;
            vfs__rel_node(node);
        }
    }
}
struct task_vm *task_vm__create(u64 cr3, int tgid, u64 heap_end, u64 mmap_end)
{
    struct task_vm *vm = (struct task_vm *)malloc_kern(sizeof(struct task_vm));
    if (!vm)
        return 0;
    memset(vm, 0, sizeof(*vm));
    vm->refcount_ = 1;
    vm->tgid_ = tgid;
    vm->vm_lock__ = SMP_SPINLOCK_INIT;
    vm->fd_lock__ = SMP_SPINLOCK_INIT;
    vm->sig_lock__ = SMP_SPINLOCK_INIT;
    vm->sandbox_lock__ = SMP_SPINLOCK_INIT;
    vm->cr3_ = cr3;
    vm->heap_end_ = heap_end;
    vm->mmap_end_ = mmap_end;
    return vm;
}
static int send_sig_core(struct task *task, int signum, bool is_global_locked, bool is_async);
void task_vm__put(struct task_vm *vm)
{
    if (!vm)
        return;
    if (__sync_sub_and_fetch(&vm->refcount_, 1) > 0)
        return;
    bool is_user_cr3 = (vm->cr3_ != 0 && vm->cr3_ != (u64)kern_pml4__);
    if (is_user_cr3 && vmm__fetch_pml4() == (u64 *)vm->cr3_)
        vmm__set_pml4(kern_pml4__);
    if (is_user_cr3)
        mmap__flush_vm_range(vm, (u64 *)vm->cr3_, 0, 0, true);
    else
        mmap__release_shared_regions(vm);
    mmap__release_vmas(vm);
    tin_mem__release_vm(vm);
    if (vm->handles_)
    {
        hnd__table_destroy(vm->handles_);
        vm->handles_ = 0;
    }
    flock__on_tgid_exit(vm->tgid_);
    close_fd_array(vm->fds_, vm->fd_flags_);
    if (vm->unveil_paths_)
    {
        sandbox__free_unveil_paths(vm->unveil_paths_, vm->unveil_count_);
        vm->unveil_paths_ = 0;
        vm->unveil_count_ = 0;
    }
    if (is_user_cr3)
    {
        smp__tlb_shootdown(vm->cr3_, 0);
        rm_pml4((u64 *)vm->cr3_);
    }
    mfree_kern(vm);
}
void task_vm__release(struct task *t)
{
    if (!t)
        return;
    irq_flags_t gflags;
    spin_lock_irqsave(&global_task_lock__, &gflags);
    struct task_vm *vm = t->vm_;
    if (vm)
        t->vm_ = 0;
    spin_unlock_irqrestore(&global_task_lock__, gflags);
    if (vm)
    {
        if (t == cur_task && t->is_ring3_ && vm->cr3_ && vmm__fetch_pml4() == (u64 *)vm->cr3_)
            vmm__set_pml4(kern_pml4__);
        t->cr3_ = (u64)kern_pml4__;
        task_vm__put(vm);
        return;
    }
    close_fd_array(t->fds_, t->fd_flags_);
    if (t->is_ring3_ && t->cr3_)
    {
        if (vmm__fetch_pml4() == (u64 *)t->cr3_)
            vmm__set_pml4(kern_pml4__);
        smp__tlb_shootdown(t->cr3_, 0);
        rm_pml4((u64 *)t->cr3_);
        t->cr3_ = 0;
    }
}
void task__reap_dead_threads(void)
{
    for (;;)
    {
        struct task *victim = 0;
        irq_flags_t flags;
        spin_lock_irqsave(&global_task_lock__, &flags);
        if (task_queue__)
        {
            bool pid1_is_tin = false;
            struct task *probe = task_queue__;
            do
            {
                if (probe->pid_ == 1 && probe->is_tin_proc_)
                {
                    pid1_is_tin = true;
                    break;
                }
                probe = probe->global_next_;
            } while (probe && probe != task_queue__);
            struct task *curr = task_queue__;
            int total_cpus = smp__fetch_total_cpus();
            do
            {
                bool auto_reap = curr->is_thread_ || curr->is_tin_proc_ || curr->is_auto_reap_ || (pid1_is_tin && curr->ppid_ == 1 && curr->pid_ > 1);
                if (auto_reap && curr->state_ == _task_dead && !curr->is_being_reaped_)
                {
                    bool on_cpu = (__atomic_load_n(&curr->on_cpu_, __ATOMIC_ACQUIRE) != 0);
                    for (int c = 0; !on_cpu && c < total_cpus; c++)
                    {
                        struct per_cpu *cpu = smp__fetch_cpu(c);
                        if (cpu && (cpu->run_task_ == curr || cpu->prev_leaving_ == curr))
                        {
                            on_cpu = true;
                            break;
                        }
                    }
                    if (!on_cpu)
                    {
                        curr->is_being_reaped_ = true;
                        task__unlink_locked(curr);
                        victim = curr;
                        break;
                    }
                }
                curr = curr->global_next_;
            } while (curr && curr != task_queue__);
        }
        spin_unlock_irqrestore(&global_task_lock__, flags);
        if (!victim)
            break;
        rm_task_unlinked(victim);
    }
}
void task__kill_thread_group(int tgid, struct task *except)
{
    if (tgid <= 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        int cur_cpu = smp__fetch_cpu_id();
        do
        {
            if (curr != except && curr->tgid_ == tgid && curr->state_ != _task_dead)
            {
                curr->pending_signals_ |= (1U << 9);
                curr->blocked_signals_ &= ~(1U << 9);
                if (curr->state_ == _task_blocked ||
                    curr->state_ == _task_sleeping ||
                    curr->state_ == _task_waiting)
                    curr->state_ = _task_running;
                if (curr->assigned_cpu_ != cur_cpu)
                    smp__send_ipi(curr->assigned_cpu_, IPI_RESCHEDULE);
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
}
void rm_task_unlinked(struct task *t)
{
    if (!t)
        return;
    irq_flags_t flags;
    int total_cpus = smp__fetch_total_cpus();
    for (int c = 0; c < total_cpus; c++)
    {
        struct per_cpu *cpu = smp__fetch_cpu(c);
        if (cpu)
        {
            while (cpu->run_task_ == t || cpu->prev_leaving_ == t)
            {
                smp__send_ipi(c, IPI_RESCHEDULE);
                for (int spin = 0; spin < 2000; spin++)
                {
                    if (cpu->run_task_ != t && cpu->prev_leaving_ != t)
                        break;
                    __asm__ __volatile__("pause");
                }
                if (cpu->run_task_ == t || cpu->prev_leaving_ == t)
                    task__sleep(1);
            }
            if (cpu->kern_stack_ == t->kernel_stack_)
                cpu->kern_stack_ = cpu->idle_task_ ? cpu->idle_task_->kernel_stack_ : 0;
        }
    }
    while (__atomic_load_n(&t->on_cpu_, __ATOMIC_ACQUIRE) != 0)
    {
        int tgt = t->assigned_cpu_;
        if (tgt >= 0 && tgt < total_cpus)
            smp__send_ipi(tgt, IPI_RESCHEDULE);
        for (int spin = 0; spin < 2000; spin++)
        {
            if (__atomic_load_n(&t->on_cpu_, __ATOMIC_ACQUIRE) == 0)
                break;
            __asm__ __volatile__("pause");
        }
        if (__atomic_load_n(&t->on_cpu_, __ATOMIC_ACQUIRE) != 0)
            task__sleep(1);
    }
    int owner_id = t->assigned_cpu_;
    struct per_cpu *owner_cpu = smp__fetch_cpu(owner_id);
    if (owner_cpu)
    {
        spin_lock_irqsave(&owner_cpu->queue_lock__, &flags);
        bool unlinked = false;
        if (owner_cpu->run_queue_)
        {
            if (t == t->next_ && owner_cpu->run_queue_ == t)
            {
                owner_cpu->run_queue_ = 0;
                t->next_ = 0;
                t->rq_prev_ = 0;
                unlinked = true;
            }
            else if (t->rq_prev_ && t->next_ && t->rq_prev_->next_ == t && t->next_->rq_prev_ == t)
            {
                t->rq_prev_->next_ = t->next_;
                t->next_->rq_prev_ = t->rq_prev_;
                if (owner_cpu->run_queue_ == t)
                    owner_cpu->run_queue_ = t->next_;
                t->next_ = 0;
                t->rq_prev_ = 0;
                unlinked = true;
            }
        }
        if (unlinked && owner_cpu->task_cnt_ > 0)
            owner_cpu->task_cnt_--;
        spin_unlock_irqrestore(&owner_cpu->queue_lock__, flags);
    }
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (fg_task__ == t)
        fg_task__ = 0;
    if (kbd_wait_task__ == t)
        kbd_wait_task__ = 0;
    spin_unlock_irqrestore(&global_task_lock__, flags);
    extern void loop__cleanup_task(int pid);
    loop__cleanup_task(t->pid_);
    task_vm__release(t);
    if (t->kernel_stack_)
        mfree_kern((void *)(t->kernel_stack_ - KSTACK_SIZE));
    if (t->stack_base_)
        mfree_kern((void *)t->stack_base_);
    if (t->unveil_paths_)
    {
        sandbox__free_unveil_paths(t->unveil_paths_, t->unveil_count_);
        t->unveil_paths_ = 0;
        t->unveil_count_ = 0;
    }
    if (t->tin_blob_)
    {
        mfree_kern(t->tin_blob_);
        t->tin_blob_ = 0;
    }
    mfree_kern(t);
}
void rm_task(struct task *t)
{
    if (!t)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    task__unlink_locked(t);
    spin_unlock_irqrestore(&global_task_lock__, flags);
    rm_task_unlinked(t);
}
// locked: caller holds irq/global_task_lock ->
static struct task *reparent_find_parent__(struct task *exiting_task, int *out_stop_pgs, int *out_stop_sids, int *out_stop_cnt)
{
    struct task *parent = 0;
    int scnt = 0;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->ppid_ == exiting_task->pid_)
            {
                curr->ppid_ = 1;
                if (curr->state_ != _task_dead && curr->is_stopped_ && curr->pgid_ > 1 && out_stop_pgs && scnt < 16)
                {
                    bool has_pg = false;
                    for (int k = 0; k < scnt; k++)
                    {
                        if (out_stop_pgs[k] == curr->pgid_)
                        {
                            has_pg = true;
                            break;
                        }
                    }
                    if (!has_pg)
                    {
                        out_stop_pgs[scnt] = curr->pgid_;
                        out_stop_sids[scnt] = (curr->sid_ > 0) ? curr->sid_ : curr->pid_;
                        scnt++;
                    }
                }
            }
            if (exiting_task->ppid_ > 0 && curr->pid_ == exiting_task->ppid_)
                parent = curr;
            curr = curr->global_next_;
        } while (curr != task_queue__);
    }
    if (out_stop_cnt)
        *out_stop_cnt = scnt;
    return parent;
}
void task__terminate_cur(int exit_code, int exit_signal)
{
    if (!cur_task)
    {
        vmm__set_pml4(kern_pml4__);
        extern struct wait_queue waitpid_wq;
        wq__wake_all(&waitpid_wq);
        smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
        while (1)
            __asm__ __volatile__("sti\n\thlt\n\tcli");
    }
    if (cur_task->is_ring3_ && cur_task->clear_tid_ptr_ && cur_task->cr3_)
    {
        i32 zero = 0;
        uaccess__to_user((void *)cur_task->clear_tid_ptr_, &zero, sizeof(i32));
        futex__wake(cur_task->clear_tid_ptr_, 1);
        cur_task->clear_tid_ptr_ = 0;
    }
    bool is_thread = cur_task->is_thread_;
    if (!is_thread && exit_signal == 9 && cur_task->vm_ && cur_task->vm_->group_exit_sig_ > 0)
    {
        exit_signal = cur_task->vm_->group_exit_sig_;
        exit_code = 128 + exit_signal;
    }
    tin_proc__notify_exit(cur_task, exit_code);
    tin_thread__notify_exit(cur_task);
    loop__cleanup_task(cur_task->pid_);
    task_vm__release(cur_task);
    struct task *parent = 0;
    int orph_pgs[16];
    int orph_sids[16];
    int orph_cnt = 0;
    __asm__ __volatile__("cli" ::: "memory");
    smp__lock(&global_task_lock__);
    if (fg_task__ == cur_task)
        fg_task__ = 0;
    if (kbd_wait_task__ == cur_task)
        kbd_wait_task__ = 0;
    cur_task->exit_code_ = exit_code;
    cur_task->exit_signal_ = exit_signal;
    cur_task->state_ = _task_dead;
    if (!is_thread)
        parent = reparent_find_parent__(cur_task, orph_pgs, orph_sids, &orph_cnt);
    if (!is_thread && parent && parent != cur_task)
    {
        void (**p_handlers)(int) = task__sig_handlers(parent);
        int *p_flags = task__sig_action_flags(parent);
        bool is_nocldwait = (p_handlers[17] == (void (*)(int))1) || ((p_flags[17] & 0x00000002) != 0);
        if (is_nocldwait)
            cur_task->is_auto_reap_ = true;
        if (p_handlers[17] != (void (*)(int))1)
            send_sig_core(parent, 17, true, false);
    }
    smp__unlock(&global_task_lock__);
    for (int oi = 0; oi < orph_cnt; oi++)
    {
        if (is_task_pgrp_orphaned(orph_pgs[oi], orph_sids[oi]))
        {
            task__send_sig_pgrp_async(orph_pgs[oi], 1);
            task__send_sig_pgrp_async(orph_pgs[oi], 18);
        }
    }
    if (!is_thread)
    {
        extern struct wait_queue waitpid_wq;
        wq__wake_all(&waitpid_wq);
    }
    smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
    while (1)
        __asm__ __volatile__("sti\n\thlt\n\tcli");
}
int task__pop_deliverable_sig(struct task *t)
{
    if (!t)
        return 0;
    u32 unblocked = ~t->blocked_signals_;
    u32 priv = __atomic_load_n(&t->pending_signals_, __ATOMIC_ACQUIRE) & unblocked;
    if (priv)
    {
        for (int s = 1; s < 32; s++)
        {
            u32 mask = 1U << s;
            if (priv & mask)
            {
                u32 prev = __atomic_fetch_and(&t->pending_signals_, ~mask, __ATOMIC_ACQ_REL);
                if (prev & mask)
                    return s;
            }
        }
    }
    if (t->vm_)
    {
        u32 sh = __atomic_load_n(&t->vm_->shared_pending_signals_, __ATOMIC_ACQUIRE) & unblocked;
        if (sh)
        {
            irq_flags_t sf;
            spin_lock_irqsave(&t->vm_->sig_lock__, &sf);
            u32 cur_sh = t->vm_->shared_pending_signals_ & unblocked;
            int found = 0;
            if (cur_sh)
            {
                for (int s = 1; s < 32; s++)
                {
                    u32 mask = 1U << s;
                    if (cur_sh & mask)
                    {
                        t->vm_->shared_pending_signals_ &= ~mask;
                        found = s;
                        break;
                    }
                }
            }
            spin_unlock_irqrestore(&t->vm_->sig_lock__, sf);
            if (found)
                return found;
        }
    }
    return 0;
}
void task__fatal_sig(int signum)
{
    if (cur_task && !cur_task->is_exec_killed_)
    {
        if (cur_task->vm_)
            __sync_bool_compare_and_swap(&cur_task->vm_->group_exit_sig_, 0, signum);
        task__kill_thread_group(cur_task->tgid_, cur_task);
    }
    task__terminate_cur(128 + signum, signum);
}
void task__stop_cur(int signum)
{
    if (!cur_task || cur_task->pid_ <= 1)
        return;
    irq_flags_t sf = irq_save();
    smp__lock(&global_task_lock__);
    int cur_tgid = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
    int my_cpu = smp__fetch_cpu_id();
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->tgid_ == cur_tgid && curr->state_ != _task_dead)
            {
                curr->is_stopped_ = true;
                curr->stop_sig_ = signum;
                curr->stop_reported_ = false;
                curr->is_cont_pending_ = false;
                __atomic_and_fetch(&curr->pending_signals_, ~(1U << 18), __ATOMIC_RELEASE);
                if (curr != cur_task && curr->assigned_cpu_ != my_cpu)
                    smp__send_ipi(curr->assigned_cpu_, IPI_RESCHEDULE);
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    smp__unlock(&global_task_lock__);
    extern struct wait_queue waitpid_wq;
    wq__wake_all(&waitpid_wq);
    while (cur_task->is_stopped_ && cur_task->state_ != _task_dead)
    {
        smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
        __asm__ __volatile__("sti\n\thlt\n\tcli");
    }
    irq_restore(sf);
    if (cur_task->state_ == _task_dead)
        task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
}
int task__exec_quiesce_threads(void)
{
    if (!cur_task || !cur_task->vm_)
        return 0;
    int tgid = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (cur_task->is_exec_killed_ || (cur_task->vm_ && cur_task->vm_->is_exec_in_progress_))
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        task__terminate_cur(128 + 9, 9);
    }
    if (cur_task->vm_)
        cur_task->vm_->is_exec_in_progress_ = true;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        int cur_cpu = smp__fetch_cpu_id();
        do
        {
            if (curr != cur_task && curr->tgid_ == tgid)
            {
                if (cur_task->is_thread_ && !curr->is_thread_)
                {
                    int old_tid = cur_task->pid_;
                    cur_task->pid_ = tgid;
                    cur_task->is_thread_ = false;
                    cur_task->ppid_ = curr->ppid_;
                    cur_task->pgid_ = curr->pgid_;
                    cur_task->sid_ = curr->sid_;
                    cur_task->clear_tid_ptr_ = 0;
                    curr->pid_ = old_tid;
                    curr->is_thread_ = true;
                    curr->is_auto_reap_ = true;
                    if (fg_task__ == curr)
                        fg_task__ = cur_task;
                }
                curr->is_exec_killed_ = true;
                if (curr->state_ != _task_dead)
                {
                    curr->is_stopped_ = false;
                    curr->pending_signals_ |= (1U << 9);
                    curr->blocked_signals_ &= ~(1U << 9);
                    if (curr->state_ == _task_blocked || curr->state_ == _task_sleeping || curr->state_ == _task_waiting)
                        curr->state_ = _task_running;
                    if (curr->assigned_cpu_ != cur_cpu)
                        smp__send_ipi(curr->assigned_cpu_, IPI_RESCHEDULE);
                }
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    for (int iter = 0; iter < 2000; iter++)
    {
        if (cur_task->is_exec_killed_ ||
            (__atomic_load_n(&cur_task->pending_signals_, __ATOMIC_ACQUIRE) & (1U << 9)))
            task__terminate_cur(128 + 9, 9);
        task__reap_dead_threads();
        if (__atomic_load_n(&cur_task->vm_->refcount_, __ATOMIC_ACQUIRE) <= 1)
            break;
        if ((iter & 7) == 7)
            task__kill_thread_group(tgid, cur_task);
        task__sleep(2);
    }
    if (__atomic_load_n(&cur_task->vm_->refcount_, __ATOMIC_ACQUIRE) > 1)
    {
        spin_lock_irqsave(&global_task_lock__, &flags);
        if (cur_task->vm_)
            cur_task->vm_->is_exec_in_progress_ = false;
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return -err_again;
    }
    return 0;
}
void task__sync_tgid_creds(const struct task *src)
{
    if (!src || src->tgid_ <= 0)
        return;
    int tgid = src->tgid_;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr != src && curr->tgid_ == tgid && curr->state_ != _task_dead)
            {
                curr->uid_ = src->uid_;
                curr->gid_ = src->gid_;
                curr->euid_ = src->euid_;
                curr->egid_ = src->egid_;
                curr->suid_ = src->suid_;
                curr->sgid_ = src->sgid_;
                curr->ngroups_ = src->ngroups_;
                for (int i = 0; i < TASK_MAX_GROUPS; i++)
                    curr->groups_[i] = src->groups_[i];
                memcpy(curr->username_, src->username_, sizeof(curr->username_));
                curr->is_posix_allowed_ = src->is_posix_allowed_;
                curr->is_posix_oz_ = src->is_posix_oz_;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
}
void task__sync_tgid_fs(const struct task *src)
{
    if (!src || src->tgid_ <= 0)
        return;
    int tgid = src->tgid_;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr != src && curr->tgid_ == tgid && curr->state_ != _task_dead)
            {
                memcpy(curr->root_dir_, src->root_dir_, sizeof(curr->root_dir_));
                memcpy(curr->cwd_, src->cwd_, sizeof(curr->cwd_));
                curr->umask_ = src->umask_;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
}
void task__sync_tgid_sandbox(const struct task *src)
{
    if (!src || src->tgid_ <= 0)
        return;
    int tgid = src->tgid_;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr != src && curr->tgid_ == tgid && curr->state_ != _task_dead)
            {
                curr->is_pledge_active_ = src->is_pledge_active_;
                curr->pledge_flags_ = src->pledge_flags_;
                curr->has_exec_pledge_ = src->has_exec_pledge_;
                curr->exec_pledge_flags_ = src->exec_pledge_flags_;
                curr->is_unveil_active_ = src->is_unveil_active_;
                curr->is_unveil_locked_ = src->is_unveil_locked_;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
}
int task__clone_unveil(struct task *dst, struct task *src)
{
    if (!dst || !src)
        return 0;
    bool is_active = false;
    bool is_locked = false;
    int cnt = 0;
    u32 perms[TASK_MAX_UNVEIL];
    char **paths_copy = 0;
    bool has_paths = false;
    memset(perms, 0, sizeof(perms));
    if (src->vm_)
    {
        irq_flags_t sf;
        spin_lock_irqsave(&src->vm_->sandbox_lock__, &sf);
        is_active = src->vm_->is_unveil_active_;
        is_locked = src->vm_->is_unveil_locked_;
        cnt = src->vm_->unveil_count_;
        for (int i = 0; i < TASK_MAX_UNVEIL; i++)
            perms[i] = src->vm_->unveil_perms_[i];
        has_paths = (src->vm_->unveil_paths_ != 0);
        if (has_paths)
        {
            paths_copy = sandbox__clone_unveil_paths(src->vm_->unveil_paths_, cnt);
            if (!paths_copy)
            {
                spin_unlock_irqrestore(&src->vm_->sandbox_lock__, sf);
                return -err_nomem;
            }
        }
        spin_unlock_irqrestore(&src->vm_->sandbox_lock__, sf);
    }
    else
    {
        is_active = src->is_unveil_active_;
        is_locked = src->is_unveil_locked_;
        cnt = src->unveil_count_;
        for (int i = 0; i < TASK_MAX_UNVEIL; i++)
            perms[i] = src->unveil_perms_[i];
        if (src->unveil_paths_)
        {
            paths_copy = sandbox__clone_unveil_paths(src->unveil_paths_, cnt);
            if (!paths_copy)
                return -err_nomem;
        }
    }
    dst->is_unveil_active_ = is_active;
    dst->is_unveil_locked_ = is_locked;
    if (dst->vm_)
    {
        irq_flags_t df;
        spin_lock_irqsave(&dst->vm_->sandbox_lock__, &df);
        char **old_paths = dst->vm_->unveil_paths_;
        int old_cnt = dst->vm_->unveil_count_;
        dst->vm_->is_unveil_active_ = is_active;
        dst->vm_->is_unveil_locked_ = is_locked;
        dst->vm_->unveil_count_ = cnt;
        for (int i = 0; i < TASK_MAX_UNVEIL; i++)
            dst->vm_->unveil_perms_[i] = perms[i];
        dst->vm_->unveil_paths_ = paths_copy;
        spin_unlock_irqrestore(&dst->vm_->sandbox_lock__, df);
        if (old_paths)
            sandbox__free_unveil_paths(old_paths, old_cnt);
    }
    else
    {
        if (dst->unveil_paths_)
            sandbox__free_unveil_paths(dst->unveil_paths_, dst->unveil_count_);
        dst->unveil_count_ = cnt;
        for (int i = 0; i < TASK_MAX_UNVEIL; i++)
            dst->unveil_perms_[i] = perms[i];
        dst->unveil_paths_ = paths_copy;
    }
    return 0;
}
int task__enq_thread_synced(struct task *th, struct task *src)
{
    if (!th || !src)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (src->is_exec_killed_ || (src->vm_ && src->vm_->is_exec_in_progress_))
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return -err_again;
    }
    th->uid_ = src->uid_;
    th->gid_ = src->gid_;
    th->euid_ = src->euid_;
    th->egid_ = src->egid_;
    th->suid_ = src->suid_;
    th->sgid_ = src->sgid_;
    th->ngroups_ = src->ngroups_;
    for (int i = 0; i < TASK_MAX_GROUPS; i++)
        th->groups_[i] = src->groups_[i];
    memcpy(th->username_, src->username_, sizeof(th->username_));
    th->is_posix_allowed_ = src->is_posix_allowed_;
    th->is_posix_oz_ = src->is_posix_oz_;
    memcpy(th->root_dir_, src->root_dir_, sizeof(th->root_dir_));
    memcpy(th->cwd_, src->cwd_, sizeof(th->cwd_));
    th->umask_ = src->umask_;
    th->is_pledge_active_ = src->is_pledge_active_;
    th->pledge_flags_ = src->pledge_flags_;
    th->has_exec_pledge_ = src->has_exec_pledge_;
    th->exec_pledge_flags_ = src->exec_pledge_flags_;
    th->is_unveil_active_ = src->is_unveil_active_;
    th->is_unveil_locked_ = src->is_unveil_locked_;
    if (!task_queue__)
    {
        task_queue__ = th;
        th->global_next_ = th;
    }
    else
    {
        struct task *tail = task_queue__;
        while (tail->global_next_ != task_queue__)
            tail = tail->global_next_;
        tail->global_next_ = th;
        th->global_next_ = task_queue__;
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    int best_cpu = smp__fetch_cpu_id();
    int total_cpus = smp__fetch_total_cpus();
    int min_cnt = 0x7FFFFFFF;
    for (int c = 0; c < total_cpus; c++)
    {
        struct per_cpu *cpu = smp__fetch_cpu(c);
        if (cpu && cpu->is_online_ && cpu->task_cnt_ < min_cnt)
        {
            min_cnt = cpu->task_cnt_;
            best_cpu = c;
        }
    }
    th->assigned_cpu_ = best_cpu;
    struct per_cpu *target_cpu = smp__fetch_cpu(best_cpu);
    if (target_cpu)
    {
        spin_lock_irqsave(&target_cpu->queue_lock__, &flags);
        if (!target_cpu->run_queue_)
        {
            target_cpu->run_queue_ = th;
            th->next_ = th;
            th->rq_prev_ = th;
        }
        else
        {
            struct task *head = target_cpu->run_queue_;
            struct task *tail = head->rq_prev_;
            tail->next_ = th;
            th->rq_prev_ = tail;
            th->next_ = head;
            head->rq_prev_ = th;
        }
        target_cpu->task_cnt_++;
        spin_unlock_irqrestore(&target_cpu->queue_lock__, flags);
        if (best_cpu != smp__fetch_cpu_id())
            smp__send_ipi(best_cpu, IPI_RESCHEDULE);
    }
    return 0;
}
static int send_sig_core(struct task *task, int signum, bool is_global_locked, bool is_async)
{
    if (!task || signum <= 0 || signum >= 32)
        return -err_inval;
    irq_flags_t flags = irq_save();
    if (task->state_ == _task_dead)
    {
        irq_restore(flags);
        return 0;
    }
    void (*h)(int) = task__sig_handlers(task)[signum];
    if (signum == 19 || ((signum == 20 || signum == 21 || signum == 22) && h == 0))
    {
        bool is_stop_blocked = (signum != 19) && ((task->blocked_signals_ & (1U << signum)) != 0);
        if (is_stop_blocked)
        {
            __atomic_or_fetch(&task->pending_signals_, (1U << signum), __ATOMIC_RELEASE);
            irq_restore(flags);
            return 0;
        }
        if (task->pid_ > 1)
        {
            task->is_stopped_ = true;
            task->stop_sig_ = signum;
            task->stop_reported_ = false;
            task->is_cont_pending_ = false;
            __atomic_and_fetch(&task->pending_signals_, ~(1U << 18), __ATOMIC_RELEASE);
            extern struct wait_queue waitpid_wq;
            wq__wake_all(&waitpid_wq);
            if (task->assigned_cpu_ != smp__fetch_cpu_id())
                smp__send_ipi(task->assigned_cpu_, IPI_RESCHEDULE);
            if (task == cur_task && !is_async)
            {
                while (cur_task->is_stopped_ && cur_task->state_ != _task_dead)
                {
                    smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
                    __asm__ __volatile__("sti\n\thlt\n\tcli");
                }
                irq_restore(flags);
                if (cur_task->state_ == _task_dead)
                    task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
                return 0;
            }
            if (task == cur_task)
                smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
            irq_restore(flags);
            return 0;
        }
        irq_restore(flags);
        return 0;
    }
    if (signum == 18)
    {
        bool was_stopped = task->is_stopped_;
        task->is_stopped_ = false;
        __atomic_and_fetch(&task->pending_signals_, ~((1U << 19) | (1U << 20) | (1U << 21) | (1U << 22)), __ATOMIC_RELEASE);
        if (was_stopped)
            task->is_cont_pending_ = true;
        bool has_handler = (h != 0 && h != (void (*)(int))1);
        if (task->state_ == _task_blocked || task->state_ == _task_waiting ||
            (task->state_ == _task_sleeping &&
             (has_handler || timer_ticks__ >= task->wake_tick_)))
            task->state_ = _task_running;
        if (task->assigned_cpu_ != smp__fetch_cpu_id())
            smp__send_ipi(task->assigned_cpu_, IPI_RESCHEDULE);
        if (!has_handler)
        {
            irq_restore(flags);
            if (was_stopped)
            {
                extern struct wait_queue waitpid_wq;
                wq__wake_all(&waitpid_wq);
            }
            return 0;
        }
        __atomic_or_fetch(&task->pending_signals_, (1U << 18), __ATOMIC_RELEASE);
        __asm__ __volatile__("mfence" ::: "memory");
        irq_restore(flags);
        if (was_stopped)
        {
            extern struct wait_queue waitpid_wq;
            wq__wake_all(&waitpid_wq);
        }
        return 0;
    }
    if (task->pid_ == 1 && h == 0)
    {
        __atomic_add_fetch(&task->wake_seq_, 1U, __ATOMIC_RELEASE);
        if (task->state_ == _task_blocked || task->state_ == _task_sleeping || task->state_ == _task_waiting)
            task->state_ = _task_running;
        if (task->assigned_cpu_ != smp__fetch_cpu_id())
            smp__send_ipi(task->assigned_cpu_, IPI_RESCHEDULE);
        irq_restore(flags);
        return 0;
    }
    if (signum != 9 && (h == (void (*)(int))1 || (h == 0 && !is_sig_fatal_default(signum))))
    {
        irq_restore(flags);
        return 0;
    }
    bool is_fatal_dfl = (signum == 9) || (h == 0 && is_sig_fatal_default(signum));
    bool is_blocked = (signum != 9) && ((task->blocked_signals_ & (1U << signum)) != 0);
    if (task == cur_task && is_fatal_dfl && !is_blocked && !is_async)
    {
        irq_restore(flags);
        task__fatal_sig(signum);
        return 0;
    }
    __atomic_or_fetch(&task->pending_signals_, (1U << signum), __ATOMIC_RELEASE);
    if (signum == 9)
    {
        task->is_stopped_ = false;
        task->blocked_signals_ &= ~(1U << 9);
    }
    __asm__ __volatile__("mfence" ::: "memory");
    if (!is_blocked)
    {
        if (task->state_ == _task_blocked || task->state_ == _task_sleeping || task->state_ == _task_waiting)
            task->state_ = _task_running;
        if (task->assigned_cpu_ != smp__fetch_cpu_id())
            smp__send_ipi(task->assigned_cpu_, IPI_RESCHEDULE);
        else if (task == cur_task && is_async)
            smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
    }
    irq_restore(flags);
    return 0;
}
// locked: caller holds global_task_lock__ ->
static int send_sig_group_locked(int tgid, int signum, bool is_async, bool *out_hit_cur)
{
    if (tgid <= 0 || signum <= 0 || signum >= 32 || !task_queue__)
        return -err_srch;
    struct task *rep = 0;
    struct task *unblocked = 0;
    struct task *curr = task_queue__;
    do
    {
        if (curr->tgid_ == tgid && curr->state_ != _task_dead)
        {
            if (!rep || !curr->is_thread_)
                rep = curr;
            if ((signum == 9 || !(curr->blocked_signals_ & (1U << signum))) &&
                (!unblocked || unblocked == cur_task))
                unblocked = curr;
        }
        curr = curr->global_next_;
    } while (curr && curr != task_queue__);
    if (!rep)
        return -err_srch;
    void (*h)(int) = task__sig_handlers(rep)[signum];
    bool is_stop_sig = (signum == 19) || ((signum == 20 || signum == 21 || signum == 22) && h == 0);
    if (signum == 9 || is_stop_sig || signum == 18)
    {
        curr = task_queue__;
        do
        {
            if (curr->tgid_ == tgid && curr->state_ != _task_dead)
            {
                if (curr == cur_task)
                {
                    if (out_hit_cur)
                        *out_hit_cur = true;
                }
                else
                {
                    send_sig_core(curr, signum, true, is_async);
                }
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
        return 0;
    }
    if (rep->pid_ == 1 && h == 0)
        return send_sig_core(rep, signum, true, is_async);
    if (h == (void (*)(int))1 || (h == 0 && !is_sig_fatal_default(signum)))
        return 0;
    bool is_fatal_dfl = (h == 0 && is_sig_fatal_default(signum));
    if (unblocked == cur_task && is_fatal_dfl && !is_async)
    {
        if (out_hit_cur)
            *out_hit_cur = true;
        return 0;
    }
    if (rep->vm_)
    {
        irq_flags_t sf;
        spin_lock_irqsave(&rep->vm_->sig_lock__, &sf);
        rep->vm_->shared_pending_signals_ |= (1U << signum);
        spin_unlock_irqrestore(&rep->vm_->sig_lock__, sf);
        __asm__ __volatile__("mfence" ::: "memory");
        if (unblocked)
        {
            if (unblocked->state_ == _task_blocked || unblocked->state_ == _task_sleeping || unblocked->state_ == _task_waiting)
                unblocked->state_ = _task_running;
            if (unblocked->assigned_cpu_ != smp__fetch_cpu_id())
                smp__send_ipi(unblocked->assigned_cpu_, IPI_RESCHEDULE);
            else if (unblocked == cur_task && is_async)
                smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
        }
        return 0;
    }
    return send_sig_core(unblocked ? unblocked : rep, signum, true, is_async);
}
int task__send_sig(struct task *task, int signum)
{
    return send_sig_core(task, signum, false, false);
}
int task__send_sig_async(struct task *task, int signum)
{
    return send_sig_core(task, signum, false, true);
}
int task__send_sig_group_locked_async(int tgid, int signum)
{
    return send_sig_group_locked(tgid, signum, true, 0);
}
int task__send_sig_fg_async(int signum)
{
    if (signum < 0 || signum >= 32)
        return -err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    int rc = -err_srch;
    if (fg_task__ && fg_task__->state_ != _task_dead)
        rc = send_sig_core(fg_task__, signum, true, true);
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return rc;
}
int task__kill(struct task *task)
{
    return task__send_sig(task, 2);
}
static int send_sig_pgrp_internal(int pgid, int signum, bool is_uid_checked, bool is_async)
{
    if (pgid <= 1 || signum < 0 || signum >= 32)
        return -err_inval;
    int caller_uid = (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0) ? cur_task->uid_ : -1;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    int matched = 0;
    int denied = 0;
    bool is_hit_cur = false;
    int seen_tgids[64];
    int n_seen = 0;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->pid_ > 1 && curr->pgid_ == pgid && curr->state_ != _task_dead)
            {
                int tg = curr->tgid_ ? curr->tgid_ : curr->pid_;
                bool is_seen = false;
                for (int si = 0; si < n_seen; si++)
                {
                    if (seen_tgids[si] == tg)
                    {
                        is_seen = true;
                        break;
                    }
                }
                if (!is_seen)
                {
                    if (n_seen < 64)
                        seen_tgids[n_seen++] = tg;
                    if (is_uid_checked && caller_uid >= 0 && curr->uid_ != caller_uid)
                    {
                        denied++;
                    }
                    else
                    {
                        matched++;
                        if (signum != 0)
                            send_sig_group_locked(tg, signum, is_async, &is_hit_cur);
                    }
                }
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    if (is_hit_cur && signum != 0)
        send_sig_core(cur_task, signum, false, is_async);
    if (matched > 0)
        return 0;
    return (denied > 0) ? -err_perm : -err_srch;
}
int task__send_sig_pgrp(int pgid, int signum)
{
    return send_sig_pgrp_internal(pgid, signum, false, false);
}
int task__send_sig_pgrp_async(int pgid, int signum)
{
    return send_sig_pgrp_internal(pgid, signum, false, true);
}
bool task__pgrp_accepts_sig(int pgid, int signum)
{
    if (pgid <= 1 || signum <= 0 || signum >= 32)
        return false;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    bool is_accepted = false;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->pid_ > 1 && curr->pgid_ == pgid && curr->state_ != _task_dead &&
                task__sig_handlers(curr)[signum] != (void (*)(int))1)
            {
                is_accepted = true;
                break;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return is_accepted;
}
bool is_task_pgrp_settable(const struct task *caller, int pgid)
{
    if (pgid <= 1)
        return false;
    if (!caller || !caller->is_ring3_ || caller->euid_ == 0)
        return true;
    int c_sid = (caller->sid_ > 0) ? caller->sid_ : caller->pid_;
    int c_euid = caller->euid_;
    bool has_match = (pgid == caller->pgid_ || pgid == caller->pid_);
    bool has_foreign_uid = false;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->state_ != _task_dead && curr->pid_ > 1 && curr->pgid_ == pgid)
            {
                if (curr->euid_ != c_euid && curr->uid_ != c_euid)
                {
                    has_foreign_uid = true;
                    break;
                }
                int t_sid = (curr->sid_ > 0) ? curr->sid_ : curr->pid_;
                if (t_sid == c_sid || curr->euid_ == c_euid)
                    has_match = true;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return has_match && !has_foreign_uid;
}
bool is_task_pgrp_orphaned(int pgid, int sid)
{
    if (pgid <= 1)
        return false;
    bool has_live_member = false;
    bool has_outside_parent = false;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->state_ != _task_dead && curr->pid_ > 1 && curr->pgid_ == pgid)
            {
                has_live_member = true;
                int my_sid = (sid > 0) ? sid : ((curr->sid_ > 0) ? curr->sid_ : curr->pid_);
                if (curr->ppid_ > 1)
                {
                    struct task *p = task_queue__;
                    do
                    {
                        if (p->state_ != _task_dead && p->pid_ == curr->ppid_)
                        {
                            int p_sid = (p->sid_ > 0) ? p->sid_ : p->pid_;
                            if (p_sid == my_sid && p->pgid_ != pgid)
                                has_outside_parent = true;
                            break;
                        }
                        p = p->global_next_;
                    } while (p && p != task_queue__);
                }
                if (has_outside_parent)
                    break;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return has_live_member && !has_outside_parent;
}
bool is_task_pid_alive_unstopped(int pid)
{
    if (pid <= 0)
        return false;
    bool is_live = false;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->pid_ == pid)
            {
                is_live = (curr->state_ != _task_dead && !curr->is_stopped_);
                break;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return is_live;
}
void task__restore_fg_pid(int prev_pid, const struct task *exclude)
{
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    struct task *found = 0;
    if (prev_pid > 0 && task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr != exclude && curr->pid_ == prev_pid && curr->state_ != _task_dead)
            {
                found = curr;
                break;
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    fg_task__ = found;
    spin_unlock_irqrestore(&global_task_lock__, flags);
}
int task__send_sig_pid(int pid, int signum)
{
    if (signum < 0 || signum >= 32)
        return -err_inval;
    if (pid < -1)
        return send_sig_pgrp_internal(-pid, signum, true, false);
    if (pid == -1)
        return -err_perm;
    if (pid == 0)
    {
        if (cur_task && cur_task->pgid_ > 1)
            return send_sig_pgrp_internal(cur_task->pgid_, signum, true, false);
        return (signum == 0) ? 0 : task__send_sig(cur_task, signum);
    }
    if (pid == 1)
    {
        if (signum == 9 || signum == 15 || signum == 2 || signum == 3)
            return -err_perm;
        if (signum != 0 && cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
            return -err_perm;
    }
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    struct task *target = 0;
    bool is_tgid_match = false;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->state_ != _task_dead && curr->tgid_ == pid)
            {
                target = curr;
                is_tgid_match = true;
                break;
            }
            if (curr->state_ != _task_dead && curr->pid_ == pid && !target)
                target = curr;
            curr = curr->global_next_;
        } while (curr != task_queue__);
    }
    if (!target)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return -err_srch;
    }
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->euid_ != 0 && cur_task->uid_ != target->uid_)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return -err_perm;
    }
    if (signum == 0)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return 0;
    }
    bool is_hit_cur = false;
    int sig_res = 0;
    if (is_tgid_match)
    {
        sig_res = send_sig_group_locked(pid, signum, false, &is_hit_cur);
    }
    else if (target == cur_task)
    {
        is_hit_cur = true;
    }
    else
    {
        sig_res = send_sig_core(target, signum, true, false);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    if (is_hit_cur)
        return send_sig_core(cur_task, signum, false, false);
    return sig_res;
}
int task__send_sig_tgkill(int tgid, int tid, int signum)
{
    if (tgid <= 0 || tid <= 0 || signum < 0 || signum >= 32)
        return -err_inval;
    if (cur_task && cur_task->is_ring3_ && cur_task->is_pledge_active_ &&
        !(cur_task->pledge_flags_ & PLEDGE_PROC) && tgid != cur_task->tgid_)
        return -err_perm;
    if (tgid == 1)
    {
        if (signum == 9 || signum == 15 || signum == 2 || signum == 3)
            return -err_perm;
        if (signum != 0 && cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
            return -err_perm;
    }
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    struct task *target = 0;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->state_ != _task_dead && curr->tgid_ == tgid && curr->pid_ == tid)
            {
                target = curr;
                break;
            }
            curr = curr->global_next_;
        } while (curr != task_queue__);
    }
    if (!target)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return -err_srch;
    }
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->euid_ != 0 && cur_task->uid_ != target->uid_)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return -err_perm;
    }
    if (signum == 0)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return 0;
    }
    if (signum == 9 || signum == 18 || signum == 19)
    {
        bool is_hit_cur = false;
        int rc = send_sig_group_locked(tgid, signum, false, &is_hit_cur);
        spin_unlock_irqrestore(&global_task_lock__, flags);
        if (is_hit_cur)
            return send_sig_core(cur_task, signum, false, false);
        return rc;
    }
    if (target == cur_task)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return send_sig_core(cur_task, signum, false, false);
    }
    int rc = send_sig_core(target, signum, true, false);
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return rc;
}
int task__kill_pid(int pid)
{
    if (pid <= 1)
        return -err_perm;
    return task__send_sig_pid(pid, 15);
}
static volatile u64 oom_kill_cnt__ = 0;
u64 task__oom_kill_count(void)
{
    return __atomic_load_n(&oom_kill_cnt__, __ATOMIC_RELAXED);
}
static bool is_oom_protected_task(const struct task *t)
{
    if (!t || !t->is_ring3_ || t->state_ == _task_dead)
        return true;
    if (t->pid_ <= 2 || t->tgid_ <= 2)
        return true;
    if (strcmp(t->exe_path_, "/System/asi.elf") == 0 ||
        strcmp(t->exe_path_, "/System/init.elf") == 0)
        return true;
    return false;
}
static bool is_oom_soft_daemon(const struct task *t)
{
    if (!t)
        return false;
    if (strcmp(t->exe_path_, "/System/shell.elf") == 0 ||
        strcmp(t->exe_path_, "/System/telnetd.elf") == 0 ||
        strcmp(t->exe_path_, "/System/sshd.elf") == 0)
        return true;
    return false;
}
static u64 task__oom_score_locked(const struct task *t)
{
    u64 rss_bytes = 0;
    u64 vma_bytes = 0;
    u64 hend = task__heap_end(t);
    if (hend > 0x800000000ULL)
        vma_bytes += (hend - 0x800000000ULL);
    if (t->vm_)
    {
        if (smp__trylock(&t->vm_->vm_lock__))
        {
            if (t->vm_->cr3_)
                rss_bytes = vmm__count_user_pages((u64 *)t->vm_->cr3_) * PAGE_SIZE;
            for (const struct vm_area *v = t->vm_->vmas_; v; v = v->next_)
            {
                if (v->end_ > v->start_)
                    vma_bytes += (v->end_ - v->start_);
            }
            smp__unlock(&t->vm_->vm_lock__);
        }
        else if (t->vm_->mmap_end_ > 0x1000000000ULL)
        {
            vma_bytes += (t->vm_->mmap_end_ - 0x1000000000ULL);
        }
    }
    u64 score = (rss_bytes > 0) ? rss_bytes : (vma_bytes / 16ULL);
    if (score == 0)
        score = PAGE_SIZE;
    if (is_oom_soft_daemon(t))
        score = (score > 4ULL) ? (score / 4ULL) : 1ULL;
    return score;
}
int task__oom_kill_largest(void)
{
    int victim_tgid = -1;
    u64 best_score = 0;
    bool is_victim_cur = false;
    bool is_victim_soft = true;
    char victim_name[64];
    victim_name[0] = '\0';
    int cur_tgid = cur_task ? cur_task->tgid_ : -1;
    int seen_tgids[64];
    int seen_cnt = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->is_ring3_ && curr->state_ != _task_dead)
            {
                bool has_kill = (curr->pending_signals_ & (1U << 9)) != 0;
                if (!has_kill && curr->vm_)
                    has_kill = (__atomic_load_n(&curr->vm_->shared_pending_signals_, __ATOMIC_ACQUIRE) & (1U << 9)) != 0;
                if (has_kill)
                {
                    int dying_tgid = curr->tgid_;
                    spin_unlock_irqrestore(&global_task_lock__, flags);
                    return dying_tgid;
                }
            }
            if (!is_oom_protected_task(curr))
            {
                bool is_dup = false;
                for (int s = 0; s < seen_cnt; s++)
                {
                    if (seen_tgids[s] == curr->tgid_)
                    {
                        is_dup = true;
                        break;
                    }
                }
                if (!is_dup)
                {
                    if (seen_cnt < 64)
                        seen_tgids[seen_cnt++] = curr->tgid_;
                    u64 sc = task__oom_score_locked(curr);
                    bool is_cur = (curr->tgid_ == cur_tgid);
                    bool is_soft = is_oom_soft_daemon(curr);
                    bool is_better = false;
                    if (victim_tgid < 0)
                        is_better = true;
                    else if (!is_soft && is_victim_soft)
                        is_better = true;
                    else if (is_soft == is_victim_soft && (sc > best_score || (sc == best_score && is_cur && !is_victim_cur)))
                        is_better = true;
                    if (is_better)
                    {
                        victim_tgid = curr->tgid_;
                        best_score = sc;
                        is_victim_cur = is_cur;
                        is_victim_soft = is_soft;
                        const char *nm = curr->exe_path_[0] ? curr->exe_path_ : curr->cmdline_;
                        strncpy(victim_name, nm, sizeof(victim_name) - 1U);
                        victim_name[sizeof(victim_name) - 1U] = '\0';
                    }
                }
            }
            curr = curr->global_next_;
        } while (curr && curr != task_queue__);
    }
    if (victim_tgid <= 2)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return 0;
    }
    bool is_hit_cur = false;
    send_sig_group_locked(victim_tgid, 9, false, &is_hit_cur);
    if (is_hit_cur && cur_task)
        cur_task->pending_signals_ |= (1U << 9);
    spin_unlock_irqrestore(&global_task_lock__, flags);
    __atomic_add_fetch(&oom_kill_cnt__, 1ULL, __ATOMIC_RELAXED);
    serial__puts("oom: killed pid ");
    serial__put_dec((u64)victim_tgid);
    if (victim_name[0])
    {
        serial__puts(" (");
        serial__puts(victim_name);
        serial__puts(")");
    }
    serial__puts(" rss=");
    serial__put_dec(best_score / 1024ULL);
    serial__puts("KB\n");
    return victim_tgid;
}

// end