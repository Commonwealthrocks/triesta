// exception.c
// last updated: 17/11/2026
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
    extern struct task *cur_task;
    if (regs->exc_num_ == 14 && cur_task && cur_task->cr3_)
    {
        u64 cr2;
        __asm__ __volatile__("mov %%cr2, %0" : "=r"(cr2));
        if ((regs->err_code_ & 2) && cr2 >= 0x400000000ULL && cr2 < 0x8000000000ULL)
        {
            if (vmm__handle_cow((u64 *)cur_task->cr3_, cr2))
                return;
        }
        bool is_stack = (cr2 >= (0x8000000000ULL - 0x800000ULL) && cr2 < 0x8000000000ULL);
        bool is_heap = (cur_task->heap_end_ > 0x800000000ULL && cr2 >= 0x800000000ULL && cr2 < cur_task->heap_end_);
        if ((is_stack || is_heap) && (regs->err_code_ & 1) == 0)
        {
            void *phys = pmm__malloc_page();
            if (phys)
            {
                u64 fault_page = cr2 & ~4095ULL;
                memset(phys, 0, 4096);
                if (!vmm__map_page((u64 *)cur_task->cr3_, fault_page, (u64)phys, PAGE_PRESENT | PAGE_WRITE | PAGE_USER | PAGE_NX))
                {
                    pmm__mfree_page(phys);
                }
                else
                {
                    __asm__ __volatile__("invlpg (%0)" : : "r"(fault_page) : "memory");
                    return;
                }
            }
        }
    }
    // in a ring3 fault; you'd want to kill the process running while
    // keeping the kernel alive; this proved to be harder than expected
    if ((regs->cs_ & 3) == 3)
    {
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
        {
            int sig = 11;
            if (regs->exc_num_ == 0 || regs->exc_num_ == 16 || regs->exc_num_ == 19)
                sig = 8;
            else if (regs->exc_num_ == 6)
                sig = 4;
            else if (regs->exc_num_ == 1 || regs->exc_num_ == 3)
                sig = 5;
            else if (regs->exc_num_ == 4 || regs->exc_num_ == 5 || regs->exc_num_ == 7)
                sig = 7;
            if (sig != 11 && cur_task->sig_handlers_[sig] != 0 &&
                cur_task->sig_handlers_[sig] != (void (*)(int))1)
            {
                if (sig__deliver_frame(cur_task, (u64 *)regs, 1, sig, cur_task->sig_handlers_[sig]) == 0)
                    return;
            }
            if (cur_task->sig_handlers_[11] != 0 &&
                cur_task->sig_handlers_[11] != (void (*)(int))1 &&
                regs->rip_ >= 0x400000000ULL &&
                regs->rsp_ >= 0x400000000ULL && regs->rsp_ < 0x8000000000ULL)
            {
                if (sig__deliver_frame(cur_task, (u64 *)regs, 1, 11, cur_task->sig_handlers_[11]) == 0)
                    return;
            }
            cur_task->exit_signal_ = sig;
            cur_task->exit_code_ = 128 + sig;
            cur_task->state_ = _task_dead;
            extern struct task *fg_task__;
            if (fg_task__ == cur_task)
                fg_task__ = 0;
            extern struct task *task_queue__;
            extern smp_spinlock_t global_task_lock__;
            struct task *parent = 0;
            irq_flags_t pflags;
            spin_lock_irqsave(&global_task_lock__, &pflags);
            if (task_queue__ && cur_task->ppid_ > 0)
            {
                struct task *curr = task_queue__;
                do
                {
                    if (curr->pid_ == cur_task->ppid_)
                    {
                        parent = curr;
                        break;
                    }
                    curr = curr->global_next_;
                } while (curr && curr != task_queue__);
            }
            spin_unlock_irqrestore(&global_task_lock__, pflags);
            if (parent && parent != cur_task)
                task__send_sig(parent, 17);
            extern struct wait_queue waitpid_wq;
            extern void wq__wake_all(struct wait_queue * wq);
            wq__wake_all(&waitpid_wq);
            task__unblock_all();
        }
        smp__send_ipi(smp__fetch_cpu_id(), 0xFD);
        while (1)
            __asm__ __volatile__("sti\n\thlt\n\tcli");
        return;
    }
    const char *emsg = (regs->exc_num_ < 32) ? exc_msgs__[regs->exc_num_] : "unknown exception";
    panic__regs(regs, emsg);
}

// end