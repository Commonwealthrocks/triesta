// scheduler.c
// last updated: 21/12/2026
#include "core/task_internal.h"
#include "arch/apic.h"
#include "arch/cpu.h"
#include "arch/tsc.h"
#include "arch/uacpi_bridge.h"
#include "core/gdt.h"
#include "core/io.h"
#include "core/serial.h"
#include "crypto/random.h"
#include "drivers/keyboard.h"
#include "drivers/xhci.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "mm/vmm.h"
static struct task main_task__;
static struct task ap_idle_tasks__[MAX_CPUS];
volatile int is_sched_ready__ = 0;
volatile u64 timer_ticks__ = 0;
static volatile u64 next_sleep_wake_tick__ = ~0ULL;
static volatile u64 next_itimer_due_ns__ = ~0ULL;
void sched__arm_sleep_tick(u64 wake_tick)
{
    u64 cur = __atomic_load_n(&next_sleep_wake_tick__, __ATOMIC_RELAXED);
    while (wake_tick < cur)
    {
        if (__atomic_compare_exchange_n(&next_sleep_wake_tick__, &cur, wake_tick, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
            break;
    }
}
void sched__arm_itimer_ns(u64 due_ns)
{
    if (due_ns == 0)
        return;
    u64 cur = __atomic_load_n(&next_itimer_due_ns__, __ATOMIC_RELAXED);
    while (due_ns < cur)
    {
        if (__atomic_compare_exchange_n(&next_itimer_due_ns__, &cur, due_ns, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
            break;
    }
}
static void kthreadd_main(void)
{
    while (1)
    {
        task__reap_dead_threads();
        uacpi_bridge__poll_work();
        xhci__poll_hotplug();
        task__sleep(25);
    }
}
void sched__finish(u64 *reg_stack)
{
    struct per_cpu *my_cpu = smp__fetch_cur_cpu();
    if (my_cpu && my_cpu->prev_leaving_)
    {
        __atomic_store_n(&my_cpu->prev_leaving_->on_cpu_, 0, __ATOMIC_RELEASE);
        my_cpu->prev_leaving_ = 0;
    }
    if (my_cpu && my_cpu->has_pend_qlock__)
    {
        irq_flags_t f = my_cpu->pend_qlock_flags__;
        my_cpu->has_pend_qlock__ = 0;
        spin_unlock_irqrestore(&my_cpu->queue_lock__, f);
    }
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->state_ == _task_running &&
        task__pending_unblocked(cur_task) &&
        reg_stack && (reg_stack[16] & 3) == 3)
    {
        __asm__ __volatile__("sti");
        void (**handlers)(int) = task__sig_handlers(cur_task);
        for (;;)
        {
            int s = task__pop_deliverable_sig(cur_task);
            if (s <= 0)
                break;
            void (*handler)(int) = handlers[s];
            if (s != 9 && handler == (void (*)(int))1)
                continue;
            if (s == 19 || ((s == 20 || s == 21 || s == 22) && handler == 0))
            {
                task__stop_cur(s);
                continue;
            }
            if (s == 9 || (handler == 0 && is_sig_fatal_default(s)))
                task__fatal_sig(s);
            u64 h_addr = (u64)handler;
            if (h_addr >= 0x400000000ULL && h_addr < 0x8000000000ULL)
            {
                sig__deliver_frame(cur_task, reg_stack, 1, s, handler);
                break;
            }
        }
        __asm__ __volatile__("cli");
    }
}
static u64 sched__common(u64 current_rsp, bool is_timer_tick)
{
    lapic__eoi();
    int cpu_id = smp__fetch_cpu_id();
    struct per_cpu *my_cpu = smp__fetch_cur_cpu();
    if (is_timer_tick && cpu_id == 0)
    {
        if (!is_apic_enabled())
            outb(0x20, 0x20);
        timer_ticks__++;
        if ((timer_ticks__ & 15ULL) == 0)
            csprng__add_entropy_u64(timer_ticks__);
        console__poll_serial();
        xhci__poll();
    }
    if (!is_sched_ready__ || !cur_task || !my_cpu)
        return current_rsp;
    if (is_timer_tick && cpu_id == 0)
    {
        if ((timer_ticks__ % 5) == 0)
        {
            extern void net__poll_try(void);
            net__poll_try();
        }
        if ((timer_ticks__ % 8) == 0)
        {
            extern void video__flush(void);
            video__flush();
        }
    }
    if (cur_task)
    {
        if ((u64)cur_task & 1)
        {
            serial__puts("err: current_task has odd ptr: ");
            serial__put_hex((u64)cur_task);
            serial__puts("\n");
        }
        cur_task->rsp_ = current_rsp;
    }
    if (is_timer_tick && cpu_id == 0 &&
        timer_ticks__ >= __atomic_load_n(&next_sleep_wake_tick__, __ATOMIC_ACQUIRE))
    {
        __atomic_store_n(&next_sleep_wake_tick__, ~0ULL, __ATOMIC_RELEASE);
        u64 earliest = ~0ULL;
        irq_flags_t gflags;
        spin_lock_irqsave(&global_task_lock__, &gflags);
        if (task_queue__)
        {
            struct task *curr = task_queue__;
            do
            {
                if (curr->state_ == _task_sleeping)
                {
                    if (timer_ticks__ >= curr->wake_tick_)
                    {
                        curr->state_ = _task_running;
                        if (curr->assigned_cpu_ != 0)
                            smp__send_ipi(curr->assigned_cpu_, IPI_RESCHEDULE);
                    }
                    else if (curr->wake_tick_ < earliest)
                    {
                        earliest = curr->wake_tick_;
                    }
                }
                curr = curr->global_next_;
            } while (curr && curr != task_queue__);
        }
        spin_unlock_irqrestore(&global_task_lock__, gflags);
        if (earliest != ~0ULL)
            sched__arm_sleep_tick(earliest);
    }
    if (is_timer_tick && cpu_id == 0)
    {
        u64 armed_ns = __atomic_load_n(&next_itimer_due_ns__, __ATOMIC_ACQUIRE);
        if (armed_ns != ~0ULL)
        {
            u64 now_ns = tsc__fetch_ns();
            if (now_ns >= armed_ns)
            {
                __atomic_store_n(&next_itimer_due_ns__, ~0ULL, __ATOMIC_RELEASE);
                u64 earliest_ns = ~0ULL;
                irq_flags_t gflags;
                spin_lock_irqsave(&global_task_lock__, &gflags);
                if (task_queue__)
                {
                    struct task *curr = task_queue__;
                    do
                    {
                        if (curr->state_ != _task_dead && curr->vm_)
                        {
                            struct task_vm *vm = curr->vm_;
                            bool should_fire = false;
                            irq_flags_t sf;
                            spin_lock_irqsave(&vm->sig_lock__, &sf);
                            u64 due = vm->itimer_real_due_ns_;
                            if (due != 0)
                            {
                                if (now_ns >= due)
                                {
                                    should_fire = true;
                                    u64 iv = vm->itimer_real_interval_ns_;
                                    if (iv != 0)
                                    {
                                        u64 steps = ((now_ns - due) / iv) + 1ULL;
                                        if (steps > (~0ULL - due) / iv)
                                            vm->itimer_real_due_ns_ = 0;
                                        else
                                        {
                                            u64 next_due = due + steps * iv;
                                            vm->itimer_real_due_ns_ = next_due;
                                            if (next_due < earliest_ns)
                                                earliest_ns = next_due;
                                        }
                                    }
                                    else
                                    {
                                        vm->itimer_real_due_ns_ = 0;
                                    }
                                }
                                else if (due < earliest_ns)
                                {
                                    earliest_ns = due;
                                }
                            }
                            spin_unlock_irqrestore(&vm->sig_lock__, sf);
                            if (should_fire)
                                task__send_sig_group_locked_async(curr->tgid_, 14);
                        }
                        curr = curr->global_next_;
                    } while (curr && curr != task_queue__);
                }
                spin_unlock_irqrestore(&global_task_lock__, gflags);
                if (earliest_ns != ~0ULL)
                    sched__arm_itimer_ns(earliest_ns);
            }
        }
    }
    if (my_cpu->preempt_cnt_ > 0 && cur_task->state_ == _task_running && !cur_task->is_stopped_)
        return current_rsp;
    struct task *next = 0;
    irq_flags_t qlock_flags;
    spin_lock_irqsave(&my_cpu->queue_lock__, &qlock_flags);
    int total_online = smp__fetch_online_cpus();
    if (my_cpu->run_queue_)
    {
        struct task *start = my_cpu->run_queue_;
        if (cur_task && cur_task != my_cpu->idle_task_ && cur_task->next_)
        {
            struct task *check = my_cpu->run_queue_;
            do
            {
                if (check == cur_task)
                {
                    start = cur_task->next_;
                    break;
                }
                check = check->next_;
            } while (check && check != my_cpu->run_queue_);
        }
        struct task *curr = start;
        do
        {
            if (!curr || ((u64)curr & 1) || (u64)curr < 0x1000)
                break;
            if (curr->state_ == _task_running && !curr->is_stopped_)
            {
                bool is_running_remote = (curr != cur_task && __atomic_load_n(&curr->on_cpu_, __ATOMIC_ACQUIRE) != 0);
                for (int c = 0; !is_running_remote && c < total_online; c++)
                {
                    if (c == cpu_id)
                        continue;
                    struct per_cpu *other = smp__fetch_cpu(c);
                    if (other && (other->run_task_ == curr || other->prev_leaving_ == curr))
                    {
                        is_running_remote = true;
                        break;
                    }
                }
                if (!is_running_remote)
                {
                    next = curr;
                    break;
                }
            }
            curr = curr->next_;
        } while (curr && curr != start);
    }
    if (!next)
    {
        for (int step = 1; step < total_online; step++)
        {
            int target_cpu = (cpu_id + step) % total_online;
            struct per_cpu *other_cpu = smp__fetch_cpu(target_cpu);
            if (!other_cpu || !other_cpu->is_online_ || other_cpu->task_cnt_ <= 1)
                continue;
            if (smp__trylock(&other_cpu->queue_lock__))
            {
                struct task *victim = 0;
                if (other_cpu->run_queue_)
                {
                    struct task *cand = other_cpu->run_queue_;
                    struct task *start_cand = cand;
                    do
                    {
                        if (!cand || ((u64)cand & 1) || (u64)cand < 0x1000)
                            break;
                        if (cand->state_ == _task_running && !cand->is_stopped_ && cand != other_cpu->idle_task_)
                        {
                            if (cand->pid_ <= 2 || cand->is_ring3_ == 0)
                            {
                                cand = cand->next_;
                                continue;
                            }
                            bool is_running_anywhere = (__atomic_load_n(&cand->on_cpu_, __ATOMIC_ACQUIRE) != 0);
                            for (int c = 0; !is_running_anywhere && c < total_online; c++)
                            {
                                struct per_cpu *cpu = smp__fetch_cpu(c);
                                if (cpu && (cpu->run_task_ == cand || cpu->prev_leaving_ == cand))
                                {
                                    is_running_anywhere = true;
                                    break;
                                }
                            }
                            if (!is_running_anywhere)
                            {
                                victim = cand;
                                break;
                            }
                        }
                        cand = cand->next_;
                    } while (cand && cand != start_cand);
                }
                if (victim && !((u64)victim & 1) && (u64)victim >= 0x1000)
                {
                    if (victim == victim->next_)
                    {
                        other_cpu->run_queue_ = 0;
                    }
                    else
                    {
                        struct task *prev = other_cpu->run_queue_;
                        while (prev->next_ != victim)
                        {
                            prev = prev->next_;
                            if (prev == other_cpu->run_queue_)
                                break;
                        }
                        if (prev->next_ == victim)
                        {
                            prev->next_ = victim->next_;
                            if (other_cpu->run_queue_ == victim)
                                other_cpu->run_queue_ = victim->next_;
                        }
                    }
                    other_cpu->task_cnt_--;
                    smp__unlock(&other_cpu->queue_lock__);
                    victim->assigned_cpu_ = cpu_id;
                    if (!my_cpu->run_queue_)
                    {
                        my_cpu->run_queue_ = victim;
                        victim->next_ = victim;
                    }
                    else
                    {
                        struct task *last = my_cpu->run_queue_;
                        while (last->next_ != my_cpu->run_queue_)
                            last = last->next_;
                        last->next_ = victim;
                        victim->next_ = my_cpu->run_queue_;
                    }
                    my_cpu->task_cnt_++;
                    next = victim;
                    break;
                }
                else
                {
                    smp__unlock(&other_cpu->queue_lock__);
                }
            }
        }
    }
    if (!next)
        next = my_cpu->idle_task_;
    struct task *prev_task = cur_task;
    if (next == prev_task)
    {
        spin_unlock_irqrestore(&my_cpu->queue_lock__, qlock_flags);
        return current_rsp;
    }
    // claim next on my_cpu before queue_lock__ release in schedule_finish
    if ((u64)next & 1)
    {
        serial__puts("FATAL ERROR: next has odd ptr: ");
        serial__put_hex((u64)next);
        serial__puts("\n");
    }
    if (prev_task)
    {
        __atomic_store_n(&prev_task->on_cpu_, 1, __ATOMIC_RELEASE);
        my_cpu->prev_leaving_ = prev_task;
        fpu__save(prev_task->fpu_state_);
        u32 lo, hi;
        __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000100U));
        prev_task->user_fs_base_ = ((u64)hi << 32) | lo;
        __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000102U));
        prev_task->user_gs_base_ = ((u64)hi << 32) | lo;
    }
    __atomic_store_n(&next->on_cpu_, 1, __ATOMIC_RELEASE);
    my_cpu->run_task_ = next;
    fpu__restore(next->fpu_state_);
    {
        u32 lo = (u32)(next->user_fs_base_ & 0xFFFFFFFFU);
        u32 hi = (u32)(next->user_fs_base_ >> 32);
        __asm__ __volatile__("wrmsr" : : "c"(0xC0000100U), "a"(lo), "d"(hi));
        lo = (u32)(next->user_gs_base_ & 0xFFFFFFFFU);
        hi = (u32)(next->user_gs_base_ >> 32);
        __asm__ __volatile__("wrmsr" : : "c"(0xC0000102U), "a"(lo), "d"(hi));
    }
    if (next->is_ring3_)
        tss__set_rsp0(next->kernel_stack_);
    my_cpu->kern_stack_ = next->kernel_stack_;
    cur_kern_stack__ = next->kernel_stack_;
    if (next->cr3_)
    {
        u64 current_cr3;
        __asm__ __volatile__("mov %%cr3, %0" : "=r"(current_cr3));
        if (current_cr3 != next->cr3_)
            __asm__ __volatile__("mov %0, %%cr3" : : "r"(next->cr3_));
    }
    my_cpu->pend_qlock_flags__ = qlock_flags;
    my_cpu->has_pend_qlock__ = 1;
    return next->rsp_;
}
u64 sched__tick(u64 current_rsp)
{
    return sched__common(current_rsp, true);
}
u64 sched__ipi(u64 current_rsp)
{
    return sched__common(current_rsp, false);
}
static void ap_idle_thread(void)
{
    while (1)
        __asm__ __volatile__("sti\n\thlt");
}
void sched__init(void)
{
    main_task__.pid_ = 0;
    main_task__.ppid_ = 0;
    main_task__.uid_ = 0;
    main_task__.gid_ = 0;
    main_task__.euid_ = 0;
    strcpy(main_task__.username_, "root");
    strcpy(main_task__.cmdline_, "[swapper]");
    main_task__.is_posix_allowed_ = 1;
    main_task__.state_ = _task_running;
    main_task__.entry_ = 0;
    main_task__.assigned_cpu_ = 0;
    u64 kernel_cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(kernel_cr3));
    main_task__.cr3_ = kernel_cr3;
    memset(main_task__.fds_, 0, sizeof(main_task__.fds_));
    strncpy(main_task__.cwd_, "/", 255);
    main_task__.cwd_[255] = '\0';
    u64 main_kstack = (u64)malloc_kern(16384);
    main_task__.stack_base_ = main_kstack;
    main_task__.kernel_stack_ = main_kstack + 16384;
    fpu__init_task(main_task__.fpu_state_);
    struct per_cpu *bsp_cpu = smp__fetch_cpu(0);
    if (bsp_cpu)
    {
        bsp_cpu->idle_task_ = &main_task__;
        bsp_cpu->kern_stack_ = main_task__.kernel_stack_;
        if (!bsp_cpu->run_task_)
            bsp_cpu->run_task_ = &main_task__;
    }
    cur_kern_stack__ = main_task__.kernel_stack_;
    tss__set_rsp0(main_task__.kernel_stack_);
    cur_task = &main_task__;
    irq_flags_t gflags;
    spin_lock_irqsave(&global_task_lock__, &gflags);
    if (!task_queue__)
    {
        task_queue__ = &main_task__;
        main_task__.global_next_ = &main_task__;
    }
    else
    {
        struct task *last = task_queue__;
        while (last->global_next_ != task_queue__)
            last = last->global_next_;
        last->global_next_ = &main_task__;
        main_task__.global_next_ = task_queue__;
    }
    spin_unlock_irqrestore(&global_task_lock__, gflags);
    int total_cpus = smp__fetch_total_cpus();
    for (int i = 1; i < total_cpus && i < MAX_CPUS; i++)
    {
        memset(&ap_idle_tasks__[i], 0, sizeof(struct task));
        ap_idle_tasks__[i].pid_ = -i;
        ap_idle_tasks__[i].ppid_ = 0;
        ap_idle_tasks__[i].uid_ = 0;
        ap_idle_tasks__[i].gid_ = 0;
        ap_idle_tasks__[i].euid_ = 0;
        strcpy(ap_idle_tasks__[i].username_, "root");
        strcpy(ap_idle_tasks__[i].cmdline_, "[idle]");
        ap_idle_tasks__[i].state_ = _task_running;
        ap_idle_tasks__[i].is_ring3_ = 0;
        ap_idle_tasks__[i].is_posix_allowed_ = 1;
        ap_idle_tasks__[i].cr3_ = kernel_cr3;
        ap_idle_tasks__[i].assigned_cpu_ = i;
        fpu__init_task(ap_idle_tasks__[i].fpu_state_);
        u64 idle_kstack = (u64)malloc_kern(16384);
        ap_idle_tasks__[i].stack_base_ = idle_kstack;
        ap_idle_tasks__[i].kernel_stack_ = idle_kstack + 16384;
        u64 *sp = (u64 *)(idle_kstack + 16384);
        sp = (u64 *)((u64)sp & ~0xFULL);
        *(--sp) = 0x10;
        *(--sp) = (u64)(idle_kstack + 16384);
        *(--sp) = 0x202;
        *(--sp) = 0x08;
        *(--sp) = (u64)ap_idle_thread;
        for (int r = 0; r < 15; r++)
            *(--sp) = 0;
        ap_idle_tasks__[i].rsp_ = (u64)sp;
        struct per_cpu *ap_cpu = smp__fetch_cpu(i);
        if (ap_cpu)
        {
            ap_cpu->idle_task_ = &ap_idle_tasks__[i];
            if (!ap_cpu->run_task_)
                ap_cpu->run_task_ = &ap_idle_tasks__[i];
        }
        spin_lock_irqsave(&global_task_lock__, &gflags);
        struct task *last = task_queue__;
        while (last->global_next_ != task_queue__)
            last = last->global_next_;
        last->global_next_ = &ap_idle_tasks__[i];
        ap_idle_tasks__[i].global_next_ = task_queue__;
        spin_unlock_irqrestore(&global_task_lock__, gflags);
    }
    mk_kthread(kthreadd_main, "[kthreadd]");
    if (!is_apic_enabled())
    {
        int divisor = 1193180 / 250;
        outb(0x43, 0x36);
        outb(0x40, (u8)(divisor & 0xFF));
        outb(0x40, (u8)((divisor >> 8) & 0xFF));
        u8 mask = inb(0x21);
        mask &= ~0x01;
        outb(0x21, mask);
    }
    is_sched_ready__ = 1;
    serial__puts("kernel: SMP work-stealing scheduler is here!\n");
}
void task__block(void)
{
    if (!cur_task)
        return;
    if (cur_task->state_ == _task_dead)
        task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
    irq_flags_t flags = irq_save();
    if (cur_task->state_ == _task_running)
        cur_task->state_ = _task_blocked;
    smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
    while (cur_task->state_ == _task_blocked)
        __asm__ __volatile__("sti\n\thlt\n\tcli");
    if (cur_task->state_ == _task_dead)
    {
        irq_restore(flags);
        task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
    }
    irq_restore(flags);
}
void task__sleep(u32 ms)
{
    if (!cur_task)
        return;
    if (cur_task->state_ == _task_dead)
        task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
    irq_flags_t flags = irq_save();
    if (cur_task->state_ == _task_dead)
    {
        irq_restore(flags);
        task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
    }
    if (cur_task->is_ring3_ && task__pending_unblocked(cur_task))
    {
        irq_restore(flags);
        return;
    }
    // 250Hz tick = 4ms
    // this'll be important later i swear
    u64 ticks = ((u64)ms + 3ULL) / 4ULL;
    cur_task->wake_tick_ = timer_ticks__ + (ticks ? ticks : 1ULL);
    cur_task->state_ = _task_sleeping;
    sched__arm_sleep_tick(cur_task->wake_tick_);
    smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
    while (cur_task->state_ == _task_sleeping)
        __asm__ __volatile__("sti\n\thlt\n\tcli");
    if (cur_task->state_ == _task_dead)
    {
        irq_restore(flags);
        task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
    }
    irq_restore(flags);
}
void task__yield(void)
{
    if (!cur_task)
        return;
    if (cur_task->state_ == _task_dead)
        task__terminate_cur(cur_task->exit_code_, cur_task->exit_signal_);
    irq_flags_t flags = irq_save();
    smp__send_ipi(smp__fetch_cpu_id(), IPI_RESCHEDULE);
    __asm__ __volatile__("sti\n\thlt\n\tcli");
    irq_restore(flags);
}
// locked: caller holds global_task_lock__ ->
void task__unblock_all_locked__(void)
{
    if (task_queue__)
    {
        struct task *t = task_queue__;
        do
        {
            if (t->state_ == _task_blocked)
            {
                t->state_ = _task_running;
                if (t->assigned_cpu_ != smp__fetch_cpu_id())
                    smp__send_ipi(t->assigned_cpu_, IPI_RESCHEDULE);
            }
            t = t->global_next_;
        } while (t && t != task_queue__);
    }
    if (main_task__.state_ == _task_blocked)
        main_task__.state_ = _task_running;
}
void task__unblock_all(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    task__unblock_all_locked__();
    spin_unlock_irqrestore(&global_task_lock__, flags);
}

// end