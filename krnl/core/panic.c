// panic.c
// last updated: 14/12/2026
#include "core/panic.h"
#include "core/serial.h"
#include "core/io.h"
#include "core/task.h"
#include "drivers/video.h"
#include "fonts/tt.h"
extern struct task *cur_task;
static void panic__hex_to_str(u64 val, char *out_buf, int digits)
{
    const char *hex_chars = "0123456789ABCDEF";
    out_buf[0] = '0';
    out_buf[1] = 'x';
    for (int i = 0; i < digits; i++)
        out_buf[digits + 1 - i] = hex_chars[(val >> (i * 4)) & 0xF];
    out_buf[digits + 2] = '\0';
}
static void panic__dec_to_str(i64 val, char *out_buf)
{
    if (val == 0)
    {
        out_buf[0] = '0';
        out_buf[1] = '\0';
        return;
    }
    int i = 0;
    bool is_neg = false;
    if (val < 0)
    {
        is_neg = true;
        val = -val;
    }
    char tmp[32];
    int t = 0;
    while (val > 0)
    {
        tmp[t++] = '0' + (val % 10);
        val /= 10;
    }
    if (is_neg)
        tmp[t++] = '-';
    while (t > 0)
        out_buf[i++] = tmp[--t];
    out_buf[i] = '\0';
}
static void panic__print_hex(u64 val, int digits)
{
    char buf[24];
    panic__hex_to_str(val, buf, digits);
    serial__puts(buf);
}
static void panic__print_dec(i64 val)
{
    char buf[32];
    panic__dec_to_str(val, buf);
    serial__puts(buf);
}
static void panic__backtrace(u64 init_rbp, int start_y, u32 fg_color)
{
    serial__puts("\nstack backtrace (RBP chain):\n");
    serial__puts("  frame  |  instruction (RIP)   |  frame pointer (RBP)\n");
    serial__puts("  -------+----------------------+---------------------\n");
    struct stack_frame
    {
        struct stack_frame *next_rbp_;
        u64 rip_;
    };
    struct stack_frame *frame = (struct stack_frame *)init_rbp;
    int frame_num = 0;
    int y = start_y;
    while (frame && frame_num < 16)
    {
        u64 addr = (u64)frame;
        if (addr < 0x1000 || (addr & 7) != 0)
        {
            serial__puts("  [corrupted frame pointer: ");
            panic__print_hex(addr, 16);
            serial__puts("]\n");
            break;
        }
        serial__puts("   #");
        panic__print_dec(frame_num);
        if (frame_num < 10)
            serial__puts(" ");
        serial__puts("   |  ");
        panic__print_hex(frame->rip_, 16);
        serial__puts("  |  ");
        panic__print_hex(addr, 16);
        serial__puts("\n");
        if (SCREEN_W >= 640 && y + 16 < SCREEN_H - 80)
        {
            char rip_buf[24];
            panic__hex_to_str(frame->rip_, rip_buf, 16);
            font__draw_string(60, y, "#", 14, fg_color);
            char num_buf[8];
            panic__dec_to_str(frame_num, num_buf);
            font__draw_string(72, y, num_buf, 14, fg_color);
            font__draw_string(96, y, "RIP: ", 14, fg_color);
            font__draw_string(136, y, rip_buf, 14, fg_color);
            y += 16;
        }
        struct stack_frame *nxt = frame->next_rbp_;
        if (nxt <= frame)
            break;
        frame = nxt;
        frame_num++;
    }
}
void kern__reboot(void)
{
    serial__puts("\nRebooting TriestaOS via 8042 keyboard controller...\n");
    __asm__ __volatile__("cli");
    for (int timeout = 0; timeout < 100000; timeout++)
    {
        if ((inb(0x64) & 0x02) == 0)
            break;
    }
    outb(0x64, 0xFE);
    struct
    {
        u16 limit_;
        u64 base_;
    } __attribute__((packed)) null_idt = {0, 0};
    __asm__ __volatile__("lidt %0; int3" : : "m"(null_idt));
    while (1)
        __asm__ __volatile__("hlt");
}
void kern__halt(void)
{
    serial__puts("\nCPU halted; power off system manually.\n");
    __asm__ __volatile__("cli");
    while (1)
        __asm__ __volatile__("hlt");
}
void panic__regs(struct exc_regs *regs, const char *reason)
{
    __asm__ __volatile__("cli");
    static volatile int is_in_panic__ = 0;
    if (is_in_panic__)
    {
        serial__puts("\n[double panic - there is no saving grace.]\n");
        while (1)
            __asm__ __volatile__("hlt");
    }
    is_in_panic__ = 1;
    serial__puts("\n\033[1;37;41m");
    serial__puts("Woah, you don't see this screen often!\033[0m\n\n");
    serial__puts("\033[1;31mpanic reason:\033[0m ");
    serial__puts(reason ? reason : "unknown fatal condition");
    serial__puts("\n");
    extern int smp__fetch_cpu_id(void);
    serial__puts("current CPU ID: ");
    panic__print_dec(smp__fetch_cpu_id());
    serial__puts("\n");
    if (cur_task)
    {
        serial__puts("Active Task : PID=");
        panic__print_dec(cur_task->pid_);
        serial__puts(", Cmd='");
        serial__puts(cur_task->cmdline_[0] ? cur_task->cmdline_ : "kernel");
        serial__puts("', User='");
        serial__puts(cur_task->username_[0] ? cur_task->username_ : "root");
        serial__puts("' (UID=");
        panic__print_dec(cur_task->uid_);
        serial__puts(", GID=");
        panic__print_dec(cur_task->gid_);
        serial__puts("), POSIX=");
        serial__puts(cur_task->is_posix_allowed_ ? "ENABLED" : "LOCKED");
        serial__puts("\n");
    }
    u64 rbp_bt = 0;
    if (regs)
    {
        serial__puts("\nregisters:\n");
        serial__puts("  RIP: ");
        panic__print_hex(regs->rip_, 16);
        serial__puts("  CS : ");
        panic__print_hex(regs->cs_, 4);
        serial__puts("  RSP: ");
        panic__print_hex(regs->rsp_, 16);
        serial__puts("  SS : ");
        panic__print_hex(regs->ss_, 4);
        serial__puts("\n  FLG: ");
        panic__print_hex(regs->rflags_, 16);
        serial__puts("  EXC: ");
        panic__print_hex(regs->exc_num_, 2);
        serial__puts("  ERR: ");
        panic__print_hex(regs->err_code_, 8);
        serial__puts("\n  RAX: ");
        panic__print_hex(regs->rax_, 16);
        serial__puts("  RBX: ");
        panic__print_hex(regs->rbx_, 16);
        serial__puts("  RCX: ");
        panic__print_hex(regs->rcx_, 16);
        serial__puts("\n  RDX: ");
        panic__print_hex(regs->rdx_, 16);
        serial__puts("  RSI: ");
        panic__print_hex(regs->rsi_, 16);
        serial__puts("  RDI: ");
        panic__print_hex(regs->rdi_, 16);
        serial__puts("\n  RBP: ");
        panic__print_hex(regs->rbp_, 16);
        serial__puts("  R8 : ");
        panic__print_hex(regs->r8_, 16);
        serial__puts("  R9 : ");
        panic__print_hex(regs->r9_, 16);
        serial__puts("\n  R10: ");
        panic__print_hex(regs->r10_, 16);
        serial__puts("  R11: ");
        panic__print_hex(regs->r11_, 16);
        serial__puts("  R12: ");
        panic__print_hex(regs->r12_, 16);
        serial__puts("\n  R13: ");
        panic__print_hex(regs->r13_, 16);
        serial__puts("  R14: ");
        panic__print_hex(regs->r14_, 16);
        serial__puts("  R15: ");
        panic__print_hex(regs->r15_, 16);
        serial__puts("\n");
        rbp_bt = regs->rbp_;
    }
    else
    {
        __asm__ __volatile__("mov %%rbp, %0" : "=r"(rbp_bt));
    }
    u64 cr0, cr2, cr3, cr4;
    __asm__ __volatile__("mov %%cr0, %0" : "=r"(cr0));
    __asm__ __volatile__("mov %%cr2, %0" : "=r"(cr2));
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    __asm__ __volatile__("mov %%cr4, %0" : "=r"(cr4));
    serial__puts("\ncontrol registers:\n");
    serial__puts("  CR0: ");
    panic__print_hex(cr0, 16);
    serial__puts("  CR2: ");
    panic__print_hex(cr2, 16);
    serial__puts("\n  CR3: ");
    panic__print_hex(cr3, 16);
    serial__puts("  CR4: ");
    panic__print_hex(cr4, 16);
    serial__puts("\n");
    if (regs && (regs->cs_ & 3) == 0 && regs->rsp_ >= 0x100000ULL && (regs->rsp_ & 7ULL) == 0)
    {
        const u64 *st = (const u64 *)regs->rsp_;
        serial__puts("  STK[0..4]: ");
        for (int si = 0; si < 5; si++)
        {
            panic__print_hex(st[si], 16);
            serial__puts(si < 4 ? " " : "\n");
        }
    }
    u32 bg_color = 0x000000AA;
    u32 fg_color = 0x00FFFFFF;
    int y = 30;
    if (is_video_active() && SCREEN_W >= 640 && SCREEN_H >= 480)
    {
        fill_rect(0, 0, SCREEN_W, SCREEN_H, bg_color);
        int center_x = SCREEN_W / 2;
        fill_rect(center_x - 140, y, 280, 26, fg_color);
        font__draw_string(center_x - 110, y + 4, "kernel panic! @~@", 18, bg_color);
        y += 45;
        font__draw_string(40, y, "reason: ", 16, fg_color);
        font__draw_string(110, y, reason ? reason : "unknown fatal condition", 16, fg_color);
        y += 24;
        if (regs)
        {
            char buf[32];
            font__draw_string(40, y, "RIP: ", 14, fg_color);
            panic__hex_to_str(regs->rip_, buf, 16);
            font__draw_string(80, y, buf, 14, fg_color);
            font__draw_string(270, y, "CS: ", 14, fg_color);
            panic__hex_to_str(regs->cs_, buf, 4);
            font__draw_string(300, y, buf, 14, fg_color);
            font__draw_string(370, y, "RSP: ", 14, fg_color);
            panic__hex_to_str(regs->rsp_, buf, 16);
            font__draw_string(410, y, buf, 14, fg_color);
            y += 20;
            font__draw_string(40, y, "CR2 (fault): ", 14, fg_color);
            panic__hex_to_str(cr2, buf, 16);
            font__draw_string(150, y, buf, 14, fg_color);
            y += 24;
        }
        font__draw_string(40, y, "stack backtrace", 14, fg_color);
        y += 20;
    }
    panic__backtrace(rbp_bt, y, fg_color);
    if (is_video_active() && SCREEN_W >= 640 && SCREEN_H >= 480)
    {
        font__draw_string(40, SCREEN_H - 40, "press [R] to reboot, [H] to halt the CPU.", 16, fg_color);
        video__flush();
    }
    serial__puts("\n\033[1;33m>>> system halted; press [R] reboot or [H] halt <<<\033[0m\n");
    while (1)
    {
        if (has_serial_rx())
        {
            char c = serial__read_byte();
            if (c == 'r' || c == 'R')
                kern__reboot();
            else if (c == 'h' || c == 'H')
                kern__halt();
        }
        if (inb(0x64) & 1)
        {
            u8 sc = inb(0x60);
            if (sc == 0x13)
                kern__reboot();
            else if (sc == 0x23)
                kern__halt();
        }
        __asm__ __volatile__("pause");
    }
}
u64 __stack_chk_guard = 0x595E9FB7A3D14200ULL;
__attribute__((noreturn, no_stack_protector)) void __stack_chk_fail(void)
{
    panic("kernel stack smashing detected");
    for (;;)
        __asm__ __volatile__("cli; hlt");
}
void panic(const char *fmt, ...)
{
    __builtin_va_list args;
    __builtin_va_start(args, fmt);
    char msg[512];
    int pos = 0;
    while (fmt && *fmt && pos < 500)
    {
        if (*fmt == '%' && *(fmt + 1))
        {
            fmt++;
            if (*fmt == 's')
            {
                const char *s = __builtin_va_arg(args, const char *);
                if (!s)
                    s = "(null)";
                while (*s && pos < 500)
                    msg[pos++] = *s++;
            }
            else if (*fmt == 'd' || *fmt == 'i')
            {
                i64 d = __builtin_va_arg(args, int);
                char b[32];
                panic__dec_to_str(d, b);
                char *bp = b;
                while (*bp && pos < 500)
                    msg[pos++] = *bp++;
            }
            else if (*fmt == 'x' || *fmt == 'p')
            {
                u64 x = __builtin_va_arg(args, u64);
                char b[32];
                panic__hex_to_str(x, b, 16);
                char *bp = b;
                while (*bp && pos < 500)
                    msg[pos++] = *bp++;
            }
            else if (*fmt == 'c')
            {
                char c = (char)__builtin_va_arg(args, int);
                msg[pos++] = c;
            }
            else
            {
                msg[pos++] = '%';
                msg[pos++] = *fmt;
            }
        }
        else
        {
            msg[pos++] = *fmt;
        }
        fmt++;
    }
    msg[pos] = '\0';
    __builtin_va_end(args);
    panic__regs(0, msg);
}

// end