// keyboard.c
// last updated: 26/12/2026
#include "keyboard.h"
#include "fs/vfs.h"
#include "arch/acpi.h"
#include "arch/apic.h"
#include "arch/ioapic.h"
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
#include "posix/termios.h"
extern volatile u64 timer_ticks__;
#define KBD_BUF_SIZE 65536
static char kbd_buf__[KBD_BUF_SIZE];
static volatile int kbd_head__ = 0;
static volatile int kbd_tail__ = 0;
static smp_spinlock_t kbd_lock__ = SMP_SPINLOCK_INIT;
static smp_spinlock_t serial_rx_lock__ = SMP_SPINLOCK_INIT;
static struct wait_queue kbd_wait__ = {SMP_SPINLOCK_INIT, 0};
static volatile int is_serial_active__ = 0;
static volatile int is_kbd_active__ = 0;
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
bool is_kbd_console(void)
{
    return is_kbd_active__ != 0;
}
static int match_console_tty_sig(u8 uc, const char **out_echo)
{
    if (!is_console_sig() || uc == 0)
        return 0;
    static const struct
    {
        int cc_idx_;
        int sig_;
        const char *echo_;
    } map[] = {
        {VINTR, 2, "^C\n"},
        {VQUIT, 3, "^\\\n"},
        {VSUSP, 20, "^Z\n"}};
    for (u32 i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        if (uc == console__fetch_cc(map[i].cc_idx_))
        {
            if (out_echo)
                *out_echo = map[i].echo_;
            return map[i].sig_;
        }
    }
    return 0;
}
static char kbd__ctrl_char(char base)
{
    if (base >= 'a' && base <= 'z')
        return (char)(base - 'a' + 1);
    if (base >= 'A' && base <= 'Z')
        return (char)(base - 'A' + 1);
    if (base == '[')
        return 0x1B;
    if (base == '\\')
        return 0x1C;
    if (base == ']')
        return 0x1D;
    if (base == '6' || base == '^')
        return 0x1E;
    if (base == '-' || base == '_')
        return 0x1F;
    return base;
}
static bool is_kbd_flow_ctl(u8 uc)
{
    if (!is_console_ixon() || uc == 0)
        return false;
    u8 vstop = console__fetch_cc(VSTOP);
    u8 vstart = console__fetch_cc(VSTART);
    if (vstop && uc == vstop)
    {
        console__set_output_paused(true);
        return true;
    }
    if (vstart && uc == vstart)
    {
        console__set_output_paused(false);
        return true;
    }
    return false;
}
static bool kbd__try_console_sig(int sig, const char *echo_str, bool flush_video)
{
    int target_pgid = console__fetch_fg_pgrp();
    if (target_pgid > 1 && !task__pgrp_accepts_sig(target_pgid, sig))
        target_pgid = 0;
    if (target_pgid <= 1)
    {
        irq_flags_t tf;
        spin_lock_irqsave(&global_task_lock__, &tf);
        if (fg_task__ && fg_task__->state_ != _task_dead &&
            task__sig_handlers(fg_task__)[sig] != (void (*)(int))1)
        {
            target_pgid = (fg_task__->pgid_ > 1) ? fg_task__->pgid_ : fg_task__->pid_;
        }
        spin_unlock_irqrestore(&global_task_lock__, tf);
    }
    if (!is_console_noflsh())
        console__flush_input();
    if (target_pgid <= 1)
        return false;
    if (is_console_echo() && echo_str)
    {
        term__print(echo_str);
        if (flush_video)
            video__flush();
    }
    if (task__send_sig_pgrp_async(target_pgid, sig) < 0)
        task__send_sig_fg_async(sig);
    wq__wake_all(&kbd_wait__);
    poll__notify();
    return true;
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
    poll__notify();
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
    if (has_serial_uart__)
        outb(0x3F8 + 1, 0x01);
    if (is_ioapic_ready())
    {
        u32 bsp_apic = is_apic_enabled() ? lapic__fetch_id() : 0U;
        u16 kbd_f = 0;
        u32 kbd_gsi = acpi__map_isa_irq_flags(1, &kbd_f);
        ioapic__route_irq_ex(kbd_gsi, 33, bsp_apic, (kbd_f & 0x0CU) == 0x0CU, (kbd_f & 0x03U) == 0x03U);
        if (has_serial_uart__)
        {
            u16 ser_f = 0;
            u32 ser_gsi = acpi__map_isa_irq_flags(4, &ser_f);
            ioapic__route_irq_ex(ser_gsi, 36, bsp_apic, (ser_f & 0x0CU) == 0x0CU, (ser_f & 0x03U) == 0x03U);
        }
    }
    else if (has_serial_uart__)
    {
        outb(0x21, inb(0x21) & ~((1 << 1) | (1 << 4)));
    }
    else
    {
        outb(0x21, inb(0x21) & ~(1 << 1));
    }
}
void kbd__hid_emit_key(u8 code, u8 mod, bool is_caps, bool is_numlock)
{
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
    static const char *const hid_fkeys__[12] =
        {
            "\033OP", "\033OQ", "\033OR", "\033OS",
            "\033[15~", "\033[17~", "\033[18~", "\033[19~",
            "\033[20~", "\033[21~", "\033[23~", "\033[24~"};
    if (code < 4U)
        return;
    bool shift = (mod & 0x22U) != 0;
    bool ctrl = (mod & 0x11U) != 0;
    bool alt = (mod & 0x44U) != 0;
    is_serial_active__ = 0;
    is_kbd_active__ = 1;
    is_shift__ = shift;
    is_ctrl__ = ctrl;
    is_alt__ = alt;
    is_caps__ = is_caps;
    if (code >= 0x3AU && code <= 0x45U)
    {
        if (alt && code <= 0x3DU)
        {
            term__switch_vt((int)(code - 0x3AU));
            return;
        }
        kbd__inject(hid_fkeys__[code - 0x3AU]);
        return;
    }
    if (code == 0x4F)
        kbd__inject_csi('C', 0);
    else if (code == 0x50)
        kbd__inject_csi('D', 0);
    else if (code == 0x51)
        kbd__inject_csi('B', 0);
    else if (code == 0x52)
        kbd__inject_csi('A', 0);
    else if (code == 0x4A)
    {
        if (shift)
            term__scroll_jump(true);
        else
            kbd__inject_csi('H', 0);
    }
    else if (code == 0x4D)
    {
        if (shift)
            term__scroll_jump(false);
        else
            kbd__inject_csi('F', 0);
    }
    else if (code == 0x49)
        kbd__inject_csi(0, '2');
    else if (code == 0x4C)
        kbd__inject_csi(0, '3');
    else if (code == 0x4B)
    {
        if (shift)
        {
            int step = term__rows() / 2;
            term__scroll_view(step > 1 ? step : 1);
        }
        else
            kbd__inject_csi(0, '5');
    }
    else if (code == 0x4E)
    {
        if (shift)
        {
            int step = term__rows() / 2;
            term__scroll_view(-(step > 1 ? step : 1));
        }
        else
            kbd__inject_csi(0, '6');
    }
    else
    {
        char c = 0;
        if (code < sizeof(hid_map__))
        {
            bool use_upper = shift;
            if (code >= 0x04U && code <= 0x1DU && is_caps)
                use_upper = !use_upper;
            c = use_upper ? hid_shift__[code] : hid_map__[code];
            if (ctrl)
                c = kbd__ctrl_char(hid_map__[code]);
        }
        else if (code == 0x54U)
            c = '/';
        else if (code == 0x55U)
            c = '*';
        else if (code == 0x56U)
            c = '-';
        else if (code == 0x57U)
            c = '+';
        else if (code == 0x58U)
            c = '\r';
        else if (code >= 0x59U && code <= 0x62U && is_numlock)
            c = (code == 0x62U) ? '0' : (char)('1' + (code - 0x59U));
        else if (code == 0x63U && is_numlock)
            c = '.';
        if (c)
        {
            bool drop = false;
            c = kbd__filter_in_char__(c, &drop);
            if (!drop && c)
            {
                if (is_kbd_flow_ctl((u8)c))
                    return;
                const char *echo_s = 0;
                int tty_sig = match_console_tty_sig((u8)c, &echo_s);
                if (tty_sig != 0)
                {
                    kbd__try_console_sig(tty_sig, echo_s, true);
                    return;
                }
                irq_flags_t kflags;
                spin_lock_irqsave(&kbd_lock__, &kflags);
                kbd__push__(c);
                kbd__wake_waiter__();
                spin_unlock_irqrestore(&kbd_lock__, kflags);
            }
        }
    }
}
void kbd__handle_hid_boot(const u8 report[8])
{
    static u8 prev_keys__[6] = {0, 0, 0, 0, 0, 0};
    if (!report)
        return;
    for (int i = 2; i < 8; i++)
    {
        if (report[i] == 0x01U)
            return;
    }
    for (int i = 2; i < 8; i++)
    {
        u8 code = report[i];
        if (code < 4U)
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
        kbd__hid_emit_key(code, report[0], is_caps__, true);
    }
    for (int i = 0; i < 6; i++)
        prev_keys__[i] = report[2 + i];
}
void kbd__irq(void)
{
    u8 sc = inb(0x60);
    is_serial_active__ = 0;
    is_kbd_active__ = 1;
    csprng__add_entropy_u64((u64)sc);
    if (sc == 0xE0)
    {
        is_ext_key__ = true;
        if (is_apic_enabled())
            lapic__eoi();
        else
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
        else if (!is_ext_key__ && is_alt__ && sc >= 0x3B && sc <= 0x3E)
            term__switch_vt((int)(sc - 0x3B));
        else if (sc == 0x48)
            kbd__inject_csi('A', 0);
        else if (sc == 0x50)
            kbd__inject_csi('B', 0);
        else if (sc == 0x4D)
            kbd__inject_csi('C', 0);
        else if (sc == 0x4B)
            kbd__inject_csi('D', 0);
        else if (sc == 0x47)
        {
            if (is_shift__)
                term__scroll_jump(true);
            else
                kbd__inject_csi('H', 0);
        }
        else if (sc == 0x4F)
        {
            if (is_shift__)
                term__scroll_jump(false);
            else
                kbd__inject_csi('F', 0);
        }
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
        {
            if (is_shift__)
            {
                int step = term__rows() / 2;
                term__scroll_view(step > 1 ? step : 1);
            }
            else
                kbd__inject_csi(0, '5');
        }
        else if (sc == 0x51)
        {
            if (is_shift__)
            {
                int step = term__rows() / 2;
                term__scroll_view(-(step > 1 ? step : 1));
            }
            else
                kbd__inject_csi(0, '6');
        }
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
            if (is_ctrl__)
                c = kbd__ctrl_char(scancode_map__[sc]);
            bool drop = false;
            c = kbd__filter_in_char__(c, &drop);
            if (drop)
                c = 0;
            if (is_kbd_flow_ctl((u8)c))
                c = 0;
            const char *echo_s = 0;
            int tty_sig = match_console_tty_sig((u8)c, &echo_s);
            if (tty_sig != 0)
            {
                is_ext_key__ = false;
                if (is_apic_enabled())
                    lapic__eoi();
                else
                    outb(0x20, 0x20);
                kbd__try_console_sig(tty_sig, echo_s, true);
                return;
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
    if (is_apic_enabled())
        lapic__eoi();
    else
        outb(0x20, 0x20);
}
void console__poll_serial(void)
{
    if (!has_serial_uart__)
        return;
    static bool last_ser_cr__ = false;
    static u64 last_ser_cr_tick__ = 0;
    for (int pass = 0; pass < 16; pass++)
    {
        irq_flags_t rx_flags;
        spin_lock_irqsave(&serial_rx_lock__, &rx_flags);
        int trig_sig = 0;
        const char *trig_echo = 0;
        char batch[128];
        int batch_len = 0;
        while (has_serial_rx() && batch_len < (int)sizeof(batch))
        {
            char sc = serial__read_byte();
            is_serial_active__ = 1;
            is_kbd_active__ = 0;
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
            if (is_kbd_flow_ctl((u8)sc))
                continue;
            const char *sig_echo = 0;
            int tty_sig = match_console_tty_sig((u8)sc, &sig_echo);
            if (tty_sig != 0)
            {
                trig_sig = tty_sig;
                trig_echo = sig_echo;
                if (!is_console_noflsh())
                    batch_len = 0;
                break;
            }
            batch[batch_len++] = sc;
        }
        if (batch_len > 0)
        {
            irq_flags_t kflags;
            spin_lock_irqsave(&kbd_lock__, &kflags);
            for (int i = 0; i < batch_len; i++)
                kbd__push__(batch[i]);
            kbd__wake_waiter__();
            spin_unlock_irqrestore(&kbd_lock__, kflags);
        }
        bool has_more = has_serial_rx();
        spin_unlock_irqrestore(&serial_rx_lock__, rx_flags);
        if (trig_sig != 0)
            kbd__try_console_sig(trig_sig, trig_echo, false);
        if (!has_more)
            break;
    }
}
void serial__irq4(void)
{
    if (is_apic_enabled())
        lapic__eoi();
    else
        outb(0x20, 0x20);
    console__poll_serial();
}
void kbd__flush_rx(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&kbd_lock__, &flags);
    kbd_head__ = 0;
    kbd_tail__ = 0;
    spin_unlock_irqrestore(&kbd_lock__, flags);
}
int kbd__avail_bytes(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&kbd_lock__, &flags);
    int avail = (kbd_head__ - kbd_tail__ + KBD_BUF_SIZE) % KBD_BUF_SIZE;
    spin_unlock_irqrestore(&kbd_lock__, flags);
    return avail;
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
        if (cur_task && task__pending_unblocked(cur_task))
        {
            spin_unlock_irqrestore(&kbd_lock__, flags);
            return -err_intr;
        }
        wq__sleep_unlock(&kbd_wait__, &kbd_lock__, &flags);
        spin_unlock_irqrestore(&kbd_lock__, flags);
        if (cur_task && task__pending_unblocked(cur_task))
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