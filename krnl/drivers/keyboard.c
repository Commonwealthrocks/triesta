// keyboard.c
// last updated: 26/11/2026
#include "keyboard.h"
#include "core/io.h"
#include "core/task.h"
#include "core/lock.h"
#include "core/wait.h"
#include "core/serial.h"
#include "core/panic.h"
#include "crypto/random.h"
#include "drivers/terminal.h"
#include "drivers/video.h"
#include "posix/errno.h"
extern volatile u64 timer_ticks__;
#define KBD_BUF_SIZE 65536
static char kbd_buf__[KBD_BUF_SIZE];
static volatile int kbd_head__ = 0;
static volatile int kbd_tail__ = 0;
static smp_spinlock_t kbd_lock__ = SMP_SPINLOCK_INIT;
static smp_spinlock_t serial_rx_lock__ = SMP_SPINLOCK_INIT;
static struct wait_queue kbd_wait__ = {SMP_SPINLOCK_INIT, 0};
static volatile int is_serial_active__ = 0;
static bool is_shift__ = false;
static bool is_ctrl__ = false;
static bool is_alt__ = false;
static bool is_caps__ = false;
static bool is_ext_key__ = false;
// so far the only keyboard layout really supported is English-US
// considering that is also my keyboard layout; sorry not sorry!
static const char scancode_map__[] =
    {
        0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
        '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\r',
        0, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
        0, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
        '*', 0, ' ', 0};
static const char scancode_shift_map__[] =
    {
        0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
        '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\r',
        0, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
        0, '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,
        '*', 0, ' ', 0};
static char kbd__filter_in_char__(char sc, bool *out_drop)
{
    *out_drop = false;
    if (sc == '\r')
    {
        if (is_console_igncr())
        {
            *out_drop = true;
            return 0;
        }
        if (is_console_icrnl())
            return '\n';
    }
    else if (sc == '\n')
    {
        if (is_console_inlcr())
            return '\r';
    }
    return sc;
}
bool is_serial_console(void)
{
    return is_serial_active__ != 0;
}
// locked: caller holds kbd_lock__ ->
static void kbd__push__(char c)
{
    int next = (kbd_head__ + 1) % KBD_BUF_SIZE;
    if (next != kbd_tail__)
    {
        kbd_buf__[kbd_head__] = c;
        kbd_head__ = next;
    }
}
// locked: caller holds kbd_lock__ ->
static void kbd__wake_waiter__(void)
{
    wq__wake_all(&kbd_wait__);
    if (kbd_wait_task__)
    {
        kbd_wait_task__->state_ = _task_running;
        kbd_wait_task__ = 0;
    }
}
void kbd__inject(const char *str)
{
    if (!str)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&kbd_lock__, &flags);
    while (*str)
        kbd__push__(*str++);
    kbd__wake_waiter__();
    spin_unlock_irqrestore(&kbd_lock__, flags);
}
static void kbd__inject_csi(char letter, char tilde_num)
{
    int mod = 1;
    if (is_shift__)
        mod += 1;
    if (is_alt__)
        mod += 2;
    if (is_ctrl__)
        mod += 4;
    char seq[16];
    int pos = 0;
    seq[pos++] = '\033';
    seq[pos++] = '[';
    if (tilde_num)
    {
        seq[pos++] = tilde_num;
        if (mod > 1)
        {
            seq[pos++] = ';';
            seq[pos++] = (char)('0' + mod);
        }
        seq[pos++] = '~';
    }
    else
    {
        if (mod > 1)
        {
            seq[pos++] = '1';
            seq[pos++] = ';';
            seq[pos++] = (char)('0' + mod);
        }
        seq[pos++] = letter;
    }
    seq[pos] = '\0';
    kbd__inject(seq);
}
void kbd__init(void)
{
    kbd_head__ = 0;
    kbd_tail__ = 0;
    is_shift__ = false;
    is_ctrl__ = false;
    is_alt__ = false;
    is_caps__ = false;
    is_ext_key__ = false;
    int timeout = 10000;
    while (timeout-- && (inb(0x64) & 2))
        ;
    outb(0x64, 0xAE);
    outb(0x3F8 + 1, 0x01);
    outb(0x21, inb(0x21) & ~((1 << 1) | (1 << 4)));
}
void kbd__handle_hid_boot(const u8 report[8])
{
    static u8 prev_keys__[6] = {0, 0, 0, 0, 0, 0};
    static const char hid_map__[] =
        {
            0, 0, 0, 0,
            'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
            'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z',
            '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
            '\r', 27, '\b', '\t', ' ', '-', '=', '[', ']', '\\', 0, ';', '\'', '`', ',', '.', '/'};
    static const char hid_shift__[] =
        {
            0, 0, 0, 0,
            'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
            'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
            '!', '@', '#', '$', '%', '^', '&', '*', '(', ')',
            '\r', 27, '\b', '\t', ' ', '_', '+', '{', '}', '|', 0, ':', '"', '~', '<', '>', '?'};
    if (!report)
        return;
    u8 mod = report[0];
    bool shift = (mod & 0x22U) != 0;
    bool ctrl = (mod & 0x11U) != 0;
    bool alt = (mod & 0x44U) != 0;
    for (int i = 2; i < 8; i++)
    {
        u8 code = report[i];
        if (code < 4)
            continue;
        bool was_down = false;
        for (int p = 0; p < 6; p++)
        {
            if (prev_keys__[p] == code)
            {
                was_down = true;
                break;
            }
        }
        if (was_down)
            continue;
        is_serial_active__ = 0;
        is_shift__ = shift;
        is_ctrl__ = ctrl;
        is_alt__ = alt;
        if (code == 0x4F)
            kbd__inject_csi('C', 0);
        else if (code == 0x50)
            kbd__inject_csi('D', 0);
        else if (code == 0x51)
            kbd__inject_csi('B', 0);
        else if (code == 0x52)
            kbd__inject_csi('A', 0);
        else if (code == 0x4A)
            kbd__inject_csi('H', 0);
        else if (code == 0x4D)
            kbd__inject_csi('F', 0);
        else if (code == 0x49)
            kbd__inject_csi(0, '2');
        else if (code == 0x4C)
            kbd__inject_csi(0, '3');
        else if (code == 0x4B)
            kbd__inject_csi(0, '5');
        else if (code == 0x4E)
            kbd__inject_csi(0, '6');
        else if (code < sizeof(hid_map__))
        {
            char c = shift ? hid_shift__[code] : hid_map__[code];
            if (ctrl && code >= 0x04 && code <= 0x1D)
                c = (char)(code - 0x04 + 1);
            bool drop = false;
            c = kbd__filter_in_char__(c, &drop);
            if (!drop && c)
            {
                if (c == 3 && is_console_sig() && fg_task__ && fg_task__->state_ != _task_dead)
                {
                    if (fg_task__->sig_handlers_[2] != 0 && fg_task__->sig_handlers_[2] != (void (*)(int))1)
                        task__send_sig(fg_task__, 2);
                    else if (fg_task__->sig_handlers_[2] != (void (*)(int))1)
                    {
                        if (is_console_echo())
                        {
                            term__print("^C\n");
                            video__flush();
                        }
                        task__kill(fg_task__);
                    }
                    continue;
                }
                irq_flags_t kflags;
                spin_lock_irqsave(&kbd_lock__, &kflags);
                kbd__push__(c);
                kbd__wake_waiter__();
                spin_unlock_irqrestore(&kbd_lock__, kflags);
            }
        }
    }
    for (int i = 0; i < 6; i++)
        prev_keys__[i] = report[2 + i];
}
void kbd__irq(void)
{
    u8 sc = inb(0x60);
    csprng__add_entropy_u64((u64)sc);
    if (sc == 0xE0)
    {
        is_ext_key__ = true;
        outb(0x20, 0x20);
        return;
    }
    if (sc & 0x80)
    {
        u8 rel = sc & ~0x80;
        if (rel == 0x2A || rel == 0x36)
            is_shift__ = false;
        else if (rel == 0x1D)
            is_ctrl__ = false;
        else if (rel == 0x38)
            is_alt__ = false;
    }
    else
    {
        is_serial_active__ = 0;
        if (sc == 0x2A || sc == 0x36)
            is_shift__ = true;
        else if (sc == 0x1D)
            is_ctrl__ = true;
        else if (sc == 0x38)
            is_alt__ = true;
        else if (sc == 0x3A)
            is_caps__ = !is_caps__;
        else if (sc == 0x48)
            kbd__inject_csi('A', 0);
        else if (sc == 0x50)
            kbd__inject_csi('B', 0);
        else if (sc == 0x4D)
            kbd__inject_csi('C', 0);
        else if (sc == 0x4B)
            kbd__inject_csi('D', 0);
        else if (sc == 0x47)
            kbd__inject_csi('H', 0);
        else if (sc == 0x4F)
            kbd__inject_csi('F', 0);
        else if (sc == 0x52)
            kbd__inject_csi(0, '2');
        else if (sc == 0x53)
        {
            if (is_ctrl__ && is_alt__)
            {
                serial__puts("\nkybrd: CTRL + ALT + DEL -> rebooting...\n");
                kern__reboot();
            }
            kbd__inject_csi(0, '3');
        }
        else if (sc == 0x49)
            kbd__inject_csi(0, '5');
        else if (sc == 0x51)
            kbd__inject_csi(0, '6');
        else if (is_ext_key__ && sc == 0x35)
        {
            irq_flags_t kflags;
            spin_lock_irqsave(&kbd_lock__, &kflags);
            kbd__push__('/');
            kbd__wake_waiter__();
            spin_unlock_irqrestore(&kbd_lock__, kflags);
        }
        else if (sc < sizeof(scancode_map__))
        {
            char c = 0;
            bool is_letter = (scancode_map__[sc] >= 'a' && scancode_map__[sc] <= 'z');
            bool use_shift = is_shift__;
            if (is_letter && is_caps__)
                use_shift = !use_shift;
            c = use_shift ? scancode_shift_map__[sc] : scancode_map__[sc];
            if (is_ctrl__ && is_letter)
                c = (char)(scancode_map__[sc] - 'a' + 1);
            bool drop = false;
            c = kbd__filter_in_char__(c, &drop);
            if (drop)
                c = 0;
            if (c == 3 && is_console_sig())
            {
                if (fg_task__ && fg_task__->state_ != _task_dead)
                {
                    if (fg_task__->sig_handlers_[2] == (void (*)(int))1)
                    {
                        // SIG_IGN lets literal 0x03 through
                    }
                    else if (fg_task__->sig_handlers_[2] != 0)
                    {
                        task__send_sig(fg_task__, 2);
                        is_ext_key__ = false;
                        outb(0x20, 0x20);
                        return;
                    }
                    else
                    {
                        if (is_console_echo())
                        {
                            term__print("^C\n");
                            video__flush();
                        }
                        task__kill(fg_task__);
                        is_ext_key__ = false;
                        outb(0x20, 0x20);
                        return;
                    }
                }
            }
            if (c)
            {
                irq_flags_t kflags;
                spin_lock_irqsave(&kbd_lock__, &kflags);
                kbd__push__(c);
                kbd__wake_waiter__();
                spin_unlock_irqrestore(&kbd_lock__, kflags);
            }
        }
    }
    is_ext_key__ = false;
    outb(0x20, 0x20);
}
void console__poll_serial(void)
{
    static bool last_ser_cr__ = false;
    static u64 last_ser_cr_tick__ = 0;
    irq_flags_t rx_flags = irq_save();
    if (!smp__trylock(&serial_rx_lock__))
    {
        irq_restore(rx_flags);
        return;
    }
    bool trig_sigint = false;
    while (has_serial_rx())
    {
        char sc = serial__read_byte();
        is_serial_active__ = 1;
        if (sc == '\r')
        {
            last_ser_cr__ = true;
            last_ser_cr_tick__ = timer_ticks__;
        }
        else if (sc == '\n')
        {
            if (last_ser_cr__ && (timer_ticks__ - last_ser_cr_tick__) <= 4ULL)
            {
                last_ser_cr__ = false;
                continue;
            }
            last_ser_cr__ = false;
        }
        else
        {
            last_ser_cr__ = false;
        }
        bool drop = false;
        sc = kbd__filter_in_char__(sc, &drop);
        if (drop)
            continue;
        if (sc == 3 && is_console_sig())
        {
            if (fg_task__ && fg_task__->state_ != _task_dead &&
                fg_task__->sig_handlers_[2] != (void (*)(int))1)
            {
                trig_sigint = true;
                continue;
            }
        }
        irq_flags_t kflags;
        spin_lock_irqsave(&kbd_lock__, &kflags);
        kbd__push__(sc);
        kbd__wake_waiter__();
        spin_unlock_irqrestore(&kbd_lock__, kflags);
    }
    smp__unlock(&serial_rx_lock__);
    irq_restore(rx_flags);
    if (trig_sigint && fg_task__ && fg_task__->state_ != _task_dead)
    {
        if (fg_task__->sig_handlers_[2] != 0 &&
            fg_task__->sig_handlers_[2] != (void (*)(int))1)
        {
            task__send_sig(fg_task__, 2);
        }
        else if (fg_task__->sig_handlers_[2] != (void (*)(int))1)
        {
            if (is_console_echo())
                term__print("^C\n");
            task__kill(fg_task__);
        }
    }
}
void serial__irq4(void)
{
    console__poll_serial();
    outb(0x20, 0x20);
}
void kbd__flush_rx(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&kbd_lock__, &flags);
    kbd_head__ = 0;
    kbd_tail__ = 0;
    spin_unlock_irqrestore(&kbd_lock__, flags);
}
char kbd__fetch_char(void)
{
    console__poll_serial();
    irq_flags_t flags;
    spin_lock_irqsave(&kbd_lock__, &flags);
    if (kbd_head__ == kbd_tail__)
    {
        spin_unlock_irqrestore(&kbd_lock__, flags);
        return 0;
    }
    char c = kbd_buf__[kbd_tail__];
    kbd_tail__ = (kbd_tail__ + 1) % KBD_BUF_SIZE;
    spin_unlock_irqrestore(&kbd_lock__, flags);
    return c;
}
int kbd__fetch_char_block_ex(char *out_c)
{
    while (1)
    {
        console__poll_serial();
        irq_flags_t flags;
        spin_lock_irqsave(&kbd_lock__, &flags);
        if (kbd_head__ != kbd_tail__)
        {
            char c = kbd_buf__[kbd_tail__];
            kbd_tail__ = (kbd_tail__ + 1) % KBD_BUF_SIZE;
            kbd_wait_task__ = 0;
            spin_unlock_irqrestore(&kbd_lock__, flags);
            if (out_c)
                *out_c = c;
            return 0;
        }
        if (cur_task && (cur_task->pending_signals_ & ~cur_task->blocked_signals_))
        {
            spin_unlock_irqrestore(&kbd_lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&kbd_wait__, &kbd_lock__, &flags);
        spin_unlock_irqrestore(&kbd_lock__, flags);
        if (cur_task && (cur_task->pending_signals_ & ~cur_task->blocked_signals_))
            return -err_intr;
    }
}
char kbd__fetch_char_block(void)
{
    char c = 0;
    if (kbd__fetch_char_block_ex(&c) < 0)
        return 0;
    return c;
}
bool has_kbd_char(void)
{
    console__poll_serial();
    irq_flags_t flags;
    spin_lock_irqsave(&kbd_lock__, &flags);
    bool has = (kbd_head__ != kbd_tail__);
    spin_unlock_irqrestore(&kbd_lock__, flags);
    return has;
}
void kbd__fetch_info(struct kbd_info *out)
{
    if (!out)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&kbd_lock__, &flags);
    int head = kbd_head__;
    int tail = kbd_tail__;
    out->serial_active_ = (is_serial_active__ != 0);
    out->shift_ = is_shift__;
    out->ctrl_ = is_ctrl__;
    out->alt_ = is_alt__;
    out->caps_ = is_caps__;
    out->buf_used_ = (u32)((head - tail + KBD_BUF_SIZE) % KBD_BUF_SIZE);
    out->buf_cap_ = KBD_BUF_SIZE - 1U;
    spin_unlock_irqrestore(&kbd_lock__, flags);
}

// end