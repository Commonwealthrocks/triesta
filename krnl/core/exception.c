// exception.c
// last updated: 26/12/2026
#include "core/panic.h"
#include "fonts/tt.h"
#include "drivers/video.h"
#include "core/task.h"
#include "core/io.h"
#include "mm/vmm.h"
#include "mm/pmm.h"
#include "fs/vfs.h"
#include "mm/heap.h"
#include "core/serial.h"
#include "core/lock.h"
#include "dlib/string.h"
static const char *exc_msgs__[] =
    {
        "00: division by NULL",
        "01: debug",
        "02: non maskable interrupt",
        "03: breakpoint",
        "04: into detected overflow",
        "05: out of bounds",
        "06: invalid opcode",
        "07: no coprocessor",
        "08: Double Fault",
        "09: coprocessor segment overrun",
        "10: bad TSS",
        "11: segment not present",
        "12: stack fault",
        "13: general protection fault",
        "14: page fault",
        "15: unknown interrupt",
        "16: coprocessor fault",
        "17: alignment check",
        "18: machine check",
        "19: SIMD floating-point exception",
        "20: virtualization exception",
        "21: control protection exception",
        "22: reserved",
        "23: reserved",
        "24: reserved",
        "25: reserved",
        "26: reserved",
        "27: reserved",
        "28: hypervisor injection exception",
        "29: VMM communication exception",
        "30: security exception",
        "31: reserved"};
static void exc__hex_to_str(u64 val, char *out_buf, int digits)
{
    const char *hex_chars = "0123456789ABCDEF";
    out_buf[0] = '0';
    out_buf[1] = 'x';
    for (int i = 0; i < digits; i++)
        out_buf[digits + 1 - i] = hex_chars[(val >> (i * 4)) & 0xF];
    out_buf[digits + 2] = '\0';
}
void exception_handler(struct exc_regs *regs)
{
    extern void syscall_entry(void);
    if (regs->exc_num_ == 1 && (regs->cs_ & 3) == 0 && regs->rip_ == (u64)syscall_entry)
    {
        regs->rflags_ |= (1ULL << 16);
        return;
    }
    extern struct task *cur_task;
    u64 saved_uaccess_rip = 0;
    if (regs->exc_num_ == 14 && (regs->cs_ & 3) == 0 && cur_task && cur_task->uaccess_recover_rip_)
    {
        saved_uaccess_rip = cur_task->uaccess_recover_rip_;
        cur_task->uaccess_recover_rip_ = 0;
    }
    if (regs->exc_num_ == 14 && cur_task && cur_task->cr3_)
    {
        u64 cr2;
        __asm__ __volatile__("mov %%cr2, %0" : "=r"(cr2));
        bool should_sti = ((regs->cs_ & 3) == 3) || ((regs->rflags_ & 0x200ULL) != 0);
        if (should_sti)
            __asm__ __volatile__("sti" ::: "memory");
        bool is_handled = false;
        if ((regs->err_code_ & 2) && cr2 >= 0x400000000ULL && cr2 < 0x8000000000ULL)
        {
            for (int cow_try = 0; cow_try < 6 && !is_handled; cow_try++)
            {
                if (vmm__handle_cow((u64 *)cur_task->cr3_, cr2))
                {
                    is_handled = true;
                    break;
                }
                if (!should_sti || pmm__fetch_free_pages() >= 128ULL)
                    break;
                if (pmm__reclaim_now(64) > 0)
                    continue;
                int victim = task__oom_kill_largest();
                if (victim > 0 && victim != cur_task->tgid_)
                {
                    task__sleep(10);
                    continue;
                }
                break;
            }
        }
        if (!is_handled)
        {
            u64 cur_heap = task__heap_end(cur_task);
            bool is_stack = (cr2 >= (0x8000000000ULL - 0x2000000ULL) && cr2 < 0x8000000000ULL);
            bool is_heap = (cur_heap > 0x800000000ULL && cr2 >= 0x800000000ULL && cr2 < cur_heap);
            if ((regs->err_code_ & 1) == 0 && cr2 >= 0x400000000ULL && cr2 < 0x8000000000ULL)
            {
                bool is_exec_fault = (regs->err_code_ & 16) != 0;
                bool is_wr_fault = (regs->err_code_ & 2) != 0;
                for (int pf_try = 0; pf_try < 6 && !is_handled; pf_try++)
                {
                    if ((is_stack || is_heap) && !is_exec_fault)
                    {
                        if (vmm__alloc_demand_page((u64 *)cur_task->cr3_, cr2))
                            is_handled = true;
                    }
                    else if (cur_task->vm_)
                    {
                        if (mmap__try_fault_vma(cur_task->vm_, (u64 *)cur_task->cr3_, cr2, is_wr_fault, is_exec_fault))
                            is_handled = true;
                    }
                    if (!is_handled && should_sti && pmm__fetch_free_pages() < 128ULL)
                    {
                        if (pmm__reclaim_now(64) > 0)
                            continue;
                        int victim = task__oom_kill_largest();
                        if (victim > 0 && victim != cur_task->tgid_)
                        {
                            task__sleep(10);
                            continue;
                        }
                    }
                    break;
                }
            }
        }
        if (should_sti)
            __asm__ __volatile__("cli" ::: "memory");
        if (is_handled)
        {
            if (saved_uaccess_rip)
                cur_task->uaccess_recover_rip_ = saved_uaccess_rip;
            return;
        }
    }
    if (saved_uaccess_rip)
    {
        regs->rip_ = saved_uaccess_rip;
        return;
    }
    // in a ring3 fault; you'd want to kill the process running while
    // keeping the kernel alive; this proved to be harder than expected
    if ((regs->cs_ & 3) == 3)
    {
        if ((regs->rflags_ & 0x200ULL) != 0 && regs->exc_num_ != 2 && regs->exc_num_ != 8 && regs->exc_num_ != 18)
            __asm__ __volatile__("sti" ::: "memory");
        int sig = 11;
        if (cur_task)
        {
            if ((cur_task->pending_signals_ & (1U << 9)) != 0 || (cur_task->vm_ && (__atomic_load_n(&cur_task->vm_->shared_pending_signals_, __ATOMIC_ACQUIRE) & (1U << 9)) != 0))
            {
                task__terminate_cur(128 + 9, 9);
                return;
            }
        }
        if (regs->exc_num_ == 0 || regs->exc_num_ == 16 || regs->exc_num_ == 19)
            sig = 8;
        else if (regs->exc_num_ == 6)
            sig = 4;
        else if (regs->exc_num_ == 1 || regs->exc_num_ == 3)
            sig = 5;
        else if (regs->exc_num_ == 4 || regs->exc_num_ == 5 || regs->exc_num_ == 7)
            sig = 7;
        if (cur_task)
        {
            void (**handlers)(int) = task__sig_handlers(cur_task);
            bool is_blocked = ((cur_task->blocked_signals_ & (1U << sig)) != 0);
            if (!is_blocked)
            {
                if (sig != 11)
                {
                    if (handlers[sig] != 0 && handlers[sig] != (void (*)(int))1 && sig__deliver_frame(cur_task, (u64 *)regs, 2, sig, handlers[sig]) != 0)
                        return;
                }
                else if (handlers[11] != 0 && handlers[11] != (void (*)(int))1 && regs->rip_ >= 0x400000000ULL && regs->rsp_ >= 0x400000000ULL && regs->rsp_ < 0x8000000000ULL)
                {
                    if (sig__deliver_frame(cur_task, (u64 *)regs, 2, 11, handlers[11]) != 0)
                        return;
                }
            }
        }
        extern void term__print(const char *str);
        extern void video__flush(void);
        char rip_str[20];
        exc__hex_to_str(regs->rip_, rip_str, 16);
        int cur_cpu = smp__fetch_cpu_id();
        u64 cur_cr3;
        __asm__ __volatile__("mov %%cr3, %0" : "=r"(cur_cr3));
        serial__puts("\n[EXCEPTION] kernel: ");
        const char *emsg = (regs->exc_num_ < 32) ? exc_msgs__[regs->exc_num_] : "general fault";
        serial__puts(emsg);
        serial__puts(" on CPU #");
        serial__putc('0' + (cur_cpu % 10));
        serial__puts(" at RIP=");
        serial__puts(rip_str);
        serial__puts(" CR3=");
        serial__put_hex(cur_cr3);
        serial__puts(" expected=");
        serial__put_hex(cur_task ? cur_task->cr3_ : 0);
        if (regs->exc_num_ == 14)
        {
            u64 cr2;
            __asm__ __volatile__("mov %%cr2, %0" : "=r"(cr2));
            char cr2_str[20];
            exc__hex_to_str(cr2, cr2_str, 16);
            serial__puts(" CR2=");
            serial__puts(cr2_str);
            serial__puts(" ERR=");
            serial__put_hex(regs->err_code_);
        }
        serial__puts("\n");
        term__print("\n[exception: ");
        term__print(emsg);
        term__print(" at ");
        term__print(rip_str);
        if (regs->exc_num_ == 14)
        {
            u64 cr2;
            __asm__ __volatile__("mov %%cr2, %0" : "=r"(cr2));
            char cr2_str[20];
            exc__hex_to_str(cr2, cr2_str, 16);
            term__print(" addr ");
            term__print(cr2_str);
        }
        term__print(" - process terminated]\n");
        video__flush();
        if (cur_task)
            task__fatal_sig(sig);
        smp__send_ipi(smp__fetch_cpu_id(), 0xFD);
        while (1)
            __asm__ __volatile__("sti\n\thlt\n\tcli");
        return;
    }
    const char *emsg = (regs->exc_num_ < 32) ? exc_msgs__[regs->exc_num_] : "unknown exception";
    panic__regs(regs, emsg);
}

// end