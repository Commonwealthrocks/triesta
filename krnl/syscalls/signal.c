// signal.c
// last updated: 26/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/task.h"
#include "core/lock.h"
#include "core/wait.h"
#include "drivers/loop.h"
#include "mm/vmm.h"
#include "mm/heap.h"
#include "fs/vfs.h"
#include "posix/signal.h"
struct sig_ucontext
{
    u64 r15_, r14_, r13_, r12_, r11_, r10_, r9_, r8_;
    u64 rbp_, rdi_, rsi_, rdx_, rcx_, rbx_, rax_;
    u64 rip_, rflags_, rsp_;
    u32 saved_blocked_;
    u32 pad_;
};
static bool is_valid_user_handler(void (*handler)(int))
{
    u64 addr = (u64)handler;
    if (addr == 0 || addr == 1)
        return true;
    return (addr >= 0x400000000ULL && addr < 0x8000000000ULL);
}
static bool is_valid_user_restorer(void (*restorer)(void))
{
    u64 addr = (u64)restorer;
    if (addr == 0)
        return true;
    return (addr >= 0x400000000ULL && addr < 0x8000000000ULL);
}
int sig__deliver_frame(struct task *task, u64 *frame, int is_irq, int sig, void (*handler)(int))
{
    if (!task || !frame || sig <= 0 || sig >= 32)
        return 0;
    u64 h_addr = (u64)handler;
    if (h_addr < 0x400000000ULL || h_addr >= 0x8000000000ULL)
        return 0;
    u64 old_rip = (is_irq == 2) ? frame[17] : (is_irq ? frame[15] : frame[13]);
    u64 old_rflags = (is_irq == 2) ? frame[19] : (is_irq ? frame[17] : frame[14]);
    u64 old_rsp = (is_irq == 2) ? frame[20] : (is_irq ? frame[18] : frame[15]);
    if (old_rsp < (0x400000008ULL + 128ULL + sizeof(struct sig_ucontext)) ||
        old_rsp > 0x8000000000ULL)
        return 0;
    void (**handlers)(int) = task__sig_handlers(task);
    void (**restorers)(void) = task__sig_restorers(task);
    u32 *action_masks = task__sig_action_masks(task);
    int *action_flags = task__sig_action_flags(task);
    irq_flags_t sf = 0;
    if (task->vm_)
        spin_lock_irqsave(&task->vm_->sig_lock__, &sf);
    void (*restorer)(void) = restorers[sig];
    u32 act_mask = action_masks[sig];
    int act_flags = action_flags[sig];
    if (task->vm_)
        spin_unlock_irqrestore(&task->vm_->sig_lock__, sf);
    if (restorer)
    {
        u64 frame_top = (old_rsp - 128ULL - sizeof(struct sig_ucontext)) & ~0xFULL;
        u64 new_sp = frame_top - sizeof(u64);
        if (new_sp < 0x400000000ULL)
            return 0;
        struct sig_ucontext uctx;
        uctx.r15_ = frame[0];
        uctx.r14_ = frame[1];
        uctx.r13_ = frame[2];
        uctx.r12_ = frame[3];
        if (is_irq)
        {
            uctx.r11_ = frame[4];
            uctx.r10_ = frame[5];
            uctx.r9_ = frame[6];
            uctx.r8_ = frame[7];
            uctx.rbp_ = frame[8];
            uctx.rdi_ = frame[9];
            uctx.rsi_ = frame[10];
            uctx.rdx_ = frame[11];
            uctx.rcx_ = frame[12];
            uctx.rbx_ = frame[13];
            uctx.rax_ = frame[14];
        }
        else
        {
            uctx.r11_ = task->is_sigret_iretq_ ? task->sigret_r11_ : frame[14];
            uctx.r10_ = frame[4];
            uctx.r9_ = frame[5];
            uctx.r8_ = frame[6];
            uctx.rbp_ = frame[7];
            uctx.rdi_ = frame[8];
            uctx.rsi_ = frame[9];
            uctx.rdx_ = frame[10];
            uctx.rcx_ = task->is_sigret_iretq_ ? task->sigret_rcx_ : frame[13];
            uctx.rbx_ = frame[11];
            uctx.rax_ = frame[12];
        }
        uctx.rip_ = old_rip;
        uctx.rflags_ = old_rflags;
        uctx.rsp_ = old_rsp;
        uctx.saved_blocked_ = task->blocked_signals_;
        uctx.pad_ = 0;
        u64 ret_addr = (u64)restorer;
        if (uaccess__to_user((void *)frame_top, &uctx, sizeof(uctx)) != 0 ||
            uaccess__to_user((void *)new_sp, &ret_addr, sizeof(u64)) != 0)
            return 0;
        task->is_sigret_iretq_ = false;
        u32 block_add = act_mask;
        if (!(act_flags & SA_NODEFER))
            block_add |= (1U << sig);
        task->blocked_signals_ |= block_add & ~((1U << 9) | (1U << 19));
        task->sig_depth_++;
        if (act_flags & SA_RESETHAND)
        {
            if (task->vm_)
                spin_lock_irqsave(&task->vm_->sig_lock__, &sf);
            handlers[sig] = 0;
            restorers[sig] = 0;
            action_flags[sig] &= ~SA_RESETHAND;
            if (task->vm_)
                spin_unlock_irqrestore(&task->vm_->sig_lock__, sf);
        }
        if (is_irq == 2)
        {
            frame[20] = new_sp;
            frame[17] = h_addr;
            frame[9] = (u64)sig;
            frame[12] = (u64)sig;
        }
        else if (is_irq)
        {
            frame[18] = new_sp;
            frame[15] = h_addr;
            frame[9] = (u64)sig;
            frame[12] = (u64)sig;
        }
        else
        {
            frame[15] = new_sp;
            frame[13] = h_addr;
            frame[8] = (u64)sig;
        }
        return 1;
    }
    u64 new_sp = old_rsp - sizeof(u64);
    if (uaccess__to_user((void *)new_sp, &old_rip, sizeof(u64)) == 0)
    {
        u32 block_add = act_mask;
        if (!(act_flags & SA_NODEFER))
            block_add |= (1U << sig);
        task->blocked_signals_ |= block_add & ~((1U << 9) | (1U << 19));
        if (act_flags & SA_RESETHAND)
        {
            if (task->vm_)
                spin_lock_irqsave(&task->vm_->sig_lock__, &sf);
            handlers[sig] = 0;
            restorers[sig] = 0;
            action_flags[sig] &= ~SA_RESETHAND;
            if (task->vm_)
                spin_unlock_irqrestore(&task->vm_->sig_lock__, sf);
        }
        if (is_irq == 2)
        {
            frame[20] = new_sp;
            frame[17] = h_addr;
            frame[9] = (u64)sig;
            frame[12] = (u64)sig;
        }
        else if (is_irq)
        {
            frame[18] = new_sp;
            frame[15] = h_addr;
            frame[9] = (u64)sig;
            frame[12] = (u64)sig;
        }
        else
        {
            frame[15] = new_sp;
            frame[13] = h_addr;
            frame[8] = (u64)sig;
        }
        return 1;
    }
    return 0;
}
u64 sys_signal_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int signum = (int)arg1;
    void (*handler)(int) = (void (*)(int))arg2;
    void (*restorer)(void) = (void (*)(void))arg3;
    if (signum <= 0 || signum >= 32)
        return (u64)-err_inval;
    if (signum == 9 || signum == 19)
        return (u64)-err_inval;
    if (!is_valid_user_handler(handler))
        return (u64)-err_fault;
    if (!is_valid_user_restorer(restorer))
        return (u64)-err_fault;
    if (!cur_task)
        return (u64)-err_perm;
    void (**handlers)(int) = task__sig_handlers(cur_task);
    void (**restorers)(void) = task__sig_restorers(cur_task);
    u32 *action_masks = task__sig_action_masks(cur_task);
    int *action_flags = task__sig_action_flags(cur_task);
    irq_flags_t sf = 0;
    if (cur_task->vm_)
        spin_lock_irqsave(&cur_task->vm_->sig_lock__, &sf);
    void (*old_handler)(int) = handlers[signum];
    handlers[signum] = handler;
    restorers[signum] = restorer;
    action_masks[signum] = 0;
    action_flags[signum] = (handler != 0 && handler != (void (*)(int))1) ? SA_RESTART : 0;
    if (handler == (void (*)(int))1)
    {
        __atomic_and_fetch(&cur_task->pending_signals_, ~(1U << signum), __ATOMIC_RELEASE);
        if (cur_task->vm_)
            cur_task->vm_->shared_pending_signals_ &= ~(1U << signum);
    }
    if (cur_task->vm_)
        spin_unlock_irqrestore(&cur_task->vm_->sig_lock__, sf);
    return (u64)old_handler;
}
u64 sys_sigprocmask_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int how = (int)arg1;
    const sigset_t *user_set = (const sigset_t *)arg2;
    sigset_t *user_oldset = (sigset_t *)arg3;
    if (!cur_task)
        return (u64)-err_perm;
    sigset_t new_set = 0;
    if (user_set)
    {
        if (how != 0 && how != 1 && how != 2)
            return (u64)-err_inval;
        if (uaccess__from_user(&new_set, user_set, sizeof(sigset_t)) != 0)
            return (u64)-err_fault;
        new_set &= ~((1U << 9) | (1U << 19));
    }
    if (user_oldset)
    {
        sigset_t old = (sigset_t)cur_task->blocked_signals_;
        if (uaccess__to_user(user_oldset, &old, sizeof(sigset_t)) != 0)
            return (u64)-err_fault;
    }
    if (user_set)
    {
        if (how == 0)
            cur_task->blocked_signals_ |= new_set;
        else if (how == 1)
            cur_task->blocked_signals_ &= ~new_set;
        else
            cur_task->blocked_signals_ = new_set;
    }
    return 0;
}
u64 sys_sigaction_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int signum = (int)arg1;
    const struct sigaction *user_act = (const struct sigaction *)arg2;
    struct sigaction *user_oldact = (struct sigaction *)arg3;
    if (!cur_task)
        return (u64)-err_perm;
    if (signum <= 0 || signum >= 32)
        return (u64)-err_inval;
    struct sigaction act;
    if (user_act)
    {
        if (signum == 9 || signum == 19)
            return (u64)-err_inval;
        if (uaccess__from_user(&act, user_act, sizeof(struct sigaction)) != 0)
            return (u64)-err_fault;
        if (!(act.sa_flags & SA_RESTORER))
            act.sa_restorer = 0;
        if (!is_valid_user_handler(act.sa_handler) || !is_valid_user_restorer(act.sa_restorer))
            return (u64)-err_fault;
    }
    void (**handlers)(int) = task__sig_handlers(cur_task);
    void (**restorers)(void) = task__sig_restorers(cur_task);
    u32 *action_masks = task__sig_action_masks(cur_task);
    int *action_flags = task__sig_action_flags(cur_task);
    if (user_oldact)
    {
        struct sigaction oldact;
        irq_flags_t sf = 0;
        if (cur_task->vm_)
            spin_lock_irqsave(&cur_task->vm_->sig_lock__, &sf);
        oldact.sa_handler = handlers[signum];
        oldact.sa_mask = (sigset_t)action_masks[signum];
        oldact.sa_flags = action_flags[signum];
        oldact.sa_restorer = restorers[signum];
        if (cur_task->vm_)
            spin_unlock_irqrestore(&cur_task->vm_->sig_lock__, sf);
        if (uaccess__to_user(user_oldact, &oldact, sizeof(struct sigaction)) != 0)
            return (u64)-err_fault;
    }
    if (user_act)
    {
        irq_flags_t sf = 0;
        if (cur_task->vm_)
            spin_lock_irqsave(&cur_task->vm_->sig_lock__, &sf);
        handlers[signum] = act.sa_handler;
        restorers[signum] = act.sa_restorer;
        action_masks[signum] = (u32)act.sa_mask;
        action_flags[signum] = act.sa_flags;
        if (act.sa_handler == (void (*)(int))1)
        {
            __atomic_and_fetch(&cur_task->pending_signals_, ~(1U << signum), __ATOMIC_RELEASE);
            if (cur_task->vm_)
                cur_task->vm_->shared_pending_signals_ &= ~(1U << signum);
        }
        if (cur_task->vm_)
            spin_unlock_irqrestore(&cur_task->vm_->sig_lock__, sf);
    }
    return 0;
}
u64 sys_tgkill_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int tgid = (int)arg1;
    int tid = (int)arg2;
    int signum = (int)arg3;
    return (u64)task__send_sig_tgkill(tgid, tid, signum);
}
u64 sys_sigpending_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    sigset_t *user_set = (sigset_t *)arg1;
    if (!cur_task)
        return (u64)-err_perm;
    if (!user_set)
        return (u64)-err_fault;
    sigset_t pend = (sigset_t)(task__all_pending_sigs(cur_task) & cur_task->blocked_signals_);
    if (uaccess__to_user(user_set, &pend, sizeof(sigset_t)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_sigreturn_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->syscall_frame_ || cur_task->sig_depth_ <= 0)
        return (u64)-err_inval;
    u64 *frame = cur_task->syscall_frame_;
    u64 user_sp = frame[15];
    if (user_sp < 0x400000000ULL || user_sp > (0x8000000000ULL - sizeof(struct sig_ucontext)))
        return (u64)-err_fault;
    struct sig_ucontext uctx;
    if (uaccess__from_user(&uctx, (const void *)user_sp, sizeof(uctx)) != 0)
        return (u64)-err_fault;
    if (uctx.rip_ < 0x400000000ULL || uctx.rip_ >= 0x8000000000ULL || uctx.rsp_ < 0x400000000ULL || uctx.rsp_ > 0x8000000000ULL)
        return (u64)-err_fault;
    cur_task->sig_depth_--;
    frame[0] = uctx.r15_;
    frame[1] = uctx.r14_;
    frame[2] = uctx.r13_;
    frame[3] = uctx.r12_;
    frame[4] = uctx.r10_;
    frame[5] = uctx.r9_;
    frame[6] = uctx.r8_;
    frame[7] = uctx.rbp_;
    frame[8] = uctx.rdi_;
    frame[9] = uctx.rsi_;
    frame[10] = uctx.rdx_;
    frame[11] = uctx.rbx_;
    frame[12] = uctx.rax_;
    frame[13] = uctx.rip_;
    frame[14] = (uctx.rflags_ & ~0x3F7100ULL) | 0x202ULL;
    frame[15] = uctx.rsp_;
    cur_task->sigret_rcx_ = uctx.rcx_;
    cur_task->sigret_r11_ = uctx.r11_;
    cur_task->is_sigret_iretq_ = true;
    cur_task->blocked_signals_ = uctx.saved_blocked_ & ~((1U << 9) | (1U << 19));
    return uctx.rax_;
}
int syscall__take_sigret(u64 *frame)
{
    if (!cur_task || !cur_task->is_sigret_iretq_ || !frame)
        return 0;
    u64 r15 = frame[0];
    u64 r14 = frame[1];
    u64 r13 = frame[2];
    u64 r12 = frame[3];
    u64 r10 = frame[4];
    u64 r9 = frame[5];
    u64 r8 = frame[6];
    u64 rbp = frame[7];
    u64 rdi = frame[8];
    u64 rsi = frame[9];
    u64 rdx = frame[10];
    u64 rbx = frame[11];
    u64 rax = frame[12];
    u64 rip = frame[13];
    u64 rflags = frame[14];
    u64 rsp = frame[15];
    u64 rcx = cur_task->sigret_rcx_;
    u64 r11 = cur_task->sigret_r11_;
    cur_task->is_sigret_iretq_ = false;
    frame[-4] = r15;
    frame[-3] = r14;
    frame[-2] = r13;
    frame[-1] = r12;
    frame[0] = r11;
    frame[1] = r10;
    frame[2] = r9;
    frame[3] = r8;
    frame[4] = rbp;
    frame[5] = rdi;
    frame[6] = rsi;
    frame[7] = rdx;
    frame[8] = rcx;
    frame[9] = rbx;
    frame[10] = rax;
    frame[11] = rip;
    frame[12] = 0x2BULL;
    frame[13] = rflags;
    frame[14] = rsp;
    frame[15] = 0x23ULL;
    return 1;
}
void syscall__check_sigs(u64 *rbp)
{
    if (!cur_task || !cur_task->is_ring3_)
        return;
    if (!task__pending_unblocked(cur_task))
        return;
    void (**handlers)(int) = task__sig_handlers(cur_task);
    int *action_flags = task__sig_action_flags(cur_task);
    for (;;)
    {
        int s = task__pop_deliverable_sig(cur_task);
        if (s <= 0)
            break;
        irq_flags_t sf = 0;
        if (cur_task->vm_)
            spin_lock_irqsave(&cur_task->vm_->sig_lock__, &sf);
        void (*handler)(int) = handlers[s];
        int a_flags = action_flags[s];
        if (cur_task->vm_)
            spin_unlock_irqrestore(&cur_task->vm_->sig_lock__, sf);
        if (s != 9 && handler == (void (*)(int))1)
            continue;
        if (s == 19 || ((s == 20 || s == 21 || s == 22) && handler == 0))
        {
            task__stop_cur(s);
            continue;
        }
        if (s == 9 || (handler == 0 && is_sig_fatal_default(s)))
            task__fatal_sig(s);
        if ((u64)handler < 0x400000000ULL || (u64)handler >= 0x8000000000ULL)
            continue;
        bool is_try_restart = cur_task->syscall_restartable_ && ((i64)rbp[12] == -err_intr) && ((a_flags & SA_RESTART) != 0);
        u64 saved_rax = rbp[12];
        u64 saved_rip = rbp[13];
        if (is_try_restart && saved_rip >= 0x400000002ULL)
        {
            rbp[12] = cur_task->last_syscall_num_;
            rbp[13] = saved_rip - 2ULL;
        }
        if (sig__deliver_frame(cur_task, rbp, 0, s, handler) == 0 && is_try_restart)
        {
            rbp[12] = saved_rax;
            rbp[13] = saved_rip;
        }
        break;
    }
}

// end