// tty_termios.c
// last updated: 27/12/2026
#include "terminal_internal.h"
#include "drivers/keyboard.h"
#include "drivers/pty.h"
#include "drivers/video.h"
#include "core/lock.h"
#include "core/serial.h"
#include "core/task.h"
#include "dlib/string.h"
#include "posix/errno.h"
#include "posix/termios.h"
static struct termios console_termios__ =
    {
        .c_iflag = ICRNL | IXON,
        .c_oflag = OPOST | ONLCR,
        .c_cflag = CS8 | CREAD,
        .c_lflag = ICANON | ECHO | ECHOE | ECHOK | ISIG | IEXTEN,
        .c_cc =
            {[VINTR] = 3, [VQUIT] = 28, [VERASE] = 127, [VKILL] = 21, [VEOF] = 4, [VTIME] = 0, [VMIN] = 1, [VSTART] = 17, [VSTOP] = 19, [VSUSP] = 26, [VWERASE] = 23, [VLNEXT] = 22}};
static u16 ws_row__ = 0;
static u16 ws_col__ = 0;
static u8 canon_buf__[4096];
static u8 canon_echoed__[4096];
static int canon_len__ = 0;
static int canon_pos__ = 0;
static bool is_canon_ready__ = false;
static smp_spinlock_t canon_lock__ = SMP_SPINLOCK_INIT;
static bool is_canon_busy__ = false;
static int canon_owner_pid__ = 0;
static volatile int console_fg_pgrp__ = 0;
static volatile int console_sid__ = 0;
static volatile bool is_console_paused__ = false;
void console__set_fg_pgrp(int pgid)
{
    __atomic_store_n(&console_fg_pgrp__, pgid, __ATOMIC_RELEASE);
    if (cur_task && cur_task->sid_ > 1)
        __atomic_store_n(&console_sid__, cur_task->sid_, __ATOMIC_RELEASE);
}
int console__fetch_fg_pgrp(void)
{
    return __atomic_load_n(&console_fg_pgrp__, __ATOMIC_ACQUIRE);
}
bool is_console_output_paused(void)
{
    return __atomic_load_n(&is_console_paused__, __ATOMIC_ACQUIRE);
}
void console__set_output_paused(bool is_paused)
{
    __atomic_store_n(&is_console_paused__, is_paused, __ATOMIC_RELEASE);
}
void console__wait_unpaused(void)
{
    if (!is_irq_enabled())
        return;
    while (__atomic_load_n(&is_console_paused__, __ATOMIC_ACQUIRE))
    {
        if (cur_task && (task__pending_unblocked(cur_task)))
            break;
        if (cur_task && cur_task->is_ring3_)
            task__sleep(2);
        else
            break;
    }
}
int console__check_bg_read(void)
{
    if (!cur_task || !cur_task->is_ring3_ || cur_task->pid_ <= 1)
        return 0;
    for (;;)
    {
        int fg = console__fetch_fg_pgrp();
        int csid = __atomic_load_n(&console_sid__, __ATOMIC_ACQUIRE);
        if (fg <= 1 || cur_task->pgid_ <= 1 || cur_task->pgid_ == fg)
            return 0;
        if (csid > 1 && cur_task->sid_ != csid)
            return 0;
        bool is_ign = (task__sig_handlers(cur_task)[21] == (void (*)(int))1);
        bool is_blk = ((cur_task->blocked_signals_ & (1U << 21)) != 0);
        if (is_ign || is_blk || is_task_pgrp_orphaned(cur_task->pgid_, cur_task->sid_))
            return -err_io;
        task__send_sig_pgrp(cur_task->pgid_, 21);
        if (task__pending_unblocked(cur_task))
            return -err_intr;
    }
}
int console__check_bg_write(void)
{
    if (!is_console_tostop() || !cur_task || !cur_task->is_ring3_ || cur_task->pid_ <= 1)
        return 0;
    for (;;)
    {
        int fg = console__fetch_fg_pgrp();
        int csid = __atomic_load_n(&console_sid__, __ATOMIC_ACQUIRE);
        if (fg <= 1 || cur_task->pgid_ <= 1 || cur_task->pgid_ == fg)
            return 0;
        if (csid > 1 && cur_task->sid_ != csid)
            return 0;
        bool is_ign = (task__sig_handlers(cur_task)[22] == (void (*)(int))1);
        bool is_blk = ((cur_task->blocked_signals_ & (1U << 22)) != 0);
        if (is_ign || is_blk)
            return 0;
        if (is_task_pgrp_orphaned(cur_task->pgid_, cur_task->sid_))
            return -err_io;
        task__send_sig_pgrp(cur_task->pgid_, 22);
        if (task__pending_unblocked(cur_task))
            return -err_intr;
    }
}
int console__check_bg_tcset(void)
{
    if (!cur_task || !cur_task->is_ring3_ || cur_task->pid_ <= 1)
        return 0;
    for (;;)
    {
        int fg = console__fetch_fg_pgrp();
        int csid = __atomic_load_n(&console_sid__, __ATOMIC_ACQUIRE);
        if (fg <= 1 || cur_task->pgid_ <= 1 || cur_task->pgid_ == fg)
            return 0;
        if (csid > 1 && cur_task->sid_ != csid)
            return 0;
        bool is_ign = (task__sig_handlers(cur_task)[22] == (void (*)(int))1);
        bool is_blk = ((cur_task->blocked_signals_ & (1U << 22)) != 0);
        if (is_ign || is_blk)
            return 0;
        if (is_task_pgrp_orphaned(cur_task->pgid_, cur_task->sid_))
            return -err_io;
        task__send_sig_pgrp(cur_task->pgid_, 22);
        if (task__pending_unblocked(cur_task))
            return -err_intr;
    }
}
int console__avail_bytes(void)
{
    if (!is_console_raw() && is_canon_ready__)
        return canon_len__ - canon_pos__;
    return kbd__avail_bytes();
}
int console__tcgets(struct termios *out_dst)
{
    if (!out_dst)
        return -err_fault;
    *out_dst = console_termios__;
    return 0;
}
int console__tcsets(const struct termios *src)
{
    if (!src)
        return -err_fault;
    int bg_rc = console__check_bg_tcset();
    if (bg_rc < 0)
        return bg_rc;
    console_termios__ = *src;
    if ((console_termios__.c_iflag & IXON) == 0)
        console__set_output_paused(false);
    return 0;
}
void console__flush_input(void)
{
    irq_flags_t f;
    spin_lock_irqsave(&canon_lock__, &f);
    canon_len__ = 0;
    canon_pos__ = 0;
    is_canon_ready__ = false;
    spin_unlock_irqrestore(&canon_lock__, f);
    kbd__flush_rx();
}
bool is_console_raw(void)
{
    return (console_termios__.c_lflag & ICANON) == 0;
}
bool is_console_echo(void)
{
    return (console_termios__.c_lflag & ECHO) != 0;
}
bool is_console_echoe(void)
{
    return (console_termios__.c_lflag & ECHOE) != 0;
}
bool is_console_echok(void)
{
    return (console_termios__.c_lflag & ECHOK) != 0;
}
bool is_console_echonl(void)
{
    return (console_termios__.c_lflag & ECHONL) != 0;
}
bool is_console_sig(void)
{
    return (console_termios__.c_lflag & ISIG) != 0;
}
bool is_console_icrnl(void)
{
    return (console_termios__.c_iflag & ICRNL) != 0;
}
bool is_console_igncr(void)
{
    return (console_termios__.c_iflag & IGNCR) != 0;
}
bool is_console_inlcr(void)
{
    return (console_termios__.c_iflag & INLCR) != 0;
}
bool is_console_onlcr(void)
{
    return (console_termios__.c_oflag & OPOST) != 0 && (console_termios__.c_oflag & ONLCR) != 0;
}
bool is_console_ixon(void)
{
    return (console_termios__.c_iflag & IXON) != 0;
}
bool is_console_tostop(void)
{
    return (console_termios__.c_lflag & TOSTOP) != 0;
}
bool is_console_noflsh(void)
{
    return (console_termios__.c_lflag & NOFLSH) != 0;
}
int console__fetch_vmin(void)
{
    return console_termios__.c_cc[VMIN];
}
int console__fetch_vtime(void)
{
    return console_termios__.c_cc[VTIME];
}
u8 console__fetch_cc(int idx)
{
    if (idx < 0 || idx >= NCCS)
        return 0;
    return console_termios__.c_cc[idx];
}
int console__fetch_winsize(struct winsize *out_ws)
{
    if (!out_ws)
        return -err_fault;
    int cw = term__cell_w();
    int ch = term__cell_h();
    if (ws_row__ > 0 && ws_col__ > 0)
    {
        out_ws->ws_row = ws_row__;
        out_ws->ws_col = ws_col__;
        out_ws->ws_xpixel = (u16)(ws_col__ * cw);
        out_ws->ws_ypixel = (u16)(ws_row__ * ch);
        return 0;
    }
    if (is_serial_console())
    {
        out_ws->ws_row = 24;
        out_ws->ws_col = 80;
        out_ws->ws_xpixel = (u16)(out_ws->ws_col * cw);
        out_ws->ws_ypixel = (u16)(out_ws->ws_row * ch);
    }
    else
    {
        out_ws->ws_xpixel = (u16)SCREEN_W;
        out_ws->ws_ypixel = (u16)SCREEN_H;
        out_ws->ws_col = (u16)term__cols();
        out_ws->ws_row = (u16)term__rows();
    }
    return 0;
}
void console__notify_resize(void)
{
    ws_row__ = 0;
    ws_col__ = 0;
    int fg_pgid = console__fetch_fg_pgrp();
    if (fg_pgid > 1)
        task__send_sig_pgrp_async(fg_pgid, 28);
    else
        task__send_sig_fg_async(28);
}
int console__set_winsize(const struct winsize *ws)
{
    if (!ws)
        return -err_fault;
    if (ws->ws_row > 0 && ws->ws_col > 0)
    {
        bool is_changed = (ws_row__ != ws->ws_row || ws_col__ != ws->ws_col);
        ws_row__ = ws->ws_row;
        ws_col__ = ws->ws_col;
        if (is_changed)
        {
            int fg_pgid = console__fetch_fg_pgrp();
            if (fg_pgid > 1)
                task__send_sig_pgrp(fg_pgid, 28);
            else
                task__send_sig_fg_async(28);
        }
    }
    return 0;
}
static void canon__pop_char__(void)
{
    bool should_erase = false;
    irq_flags_t cf;
    spin_lock_irqsave(&canon_lock__, &cf);
    if (canon_len__ > 0)
    {
        canon_len__--;
        should_erase = (canon_echoed__[canon_len__] != 0) && is_console_echo() && is_console_echoe();
    }
    spin_unlock_irqrestore(&canon_lock__, cf);
    if (should_erase)
        term__print("\b \b");
}
int console__tty_read(u8 *out_buf, u32 count, bool is_nonblock)
{
    if (!out_buf || count == 0)
        return 0;
    int bg_rc = console__check_bg_read();
    if (bg_rc < 0)
        return bg_rc;
    u32 read_count = 0;
    bool is_raw = is_console_raw();
    int vmin = console__fetch_vmin();
    int vtime = console__fetch_vtime();
    if (is_nonblock || (is_raw && vmin == 0 && vtime == 0))
    {
        while (read_count < count)
        {
            char c = kbd__fetch_char();
            if (!c)
                break;
            out_buf[read_count++] = (u8)c;
        }
        if (read_count == 0 && is_nonblock)
            return -err_again;
        return (int)read_count;
    }
    if (is_raw && vmin == 0 && vtime > 0)
    {
        extern volatile u64 timer_ticks__;
        u64 timeout_ticks = (u64)vtime * 25ULL;
        u64 start_tick = timer_ticks__;
        while (read_count < count)
        {
            char c = kbd__fetch_char();
            if (c)
            {
                out_buf[read_count++] = (u8)c;
                while (read_count < count)
                {
                    char next_c = kbd__fetch_char();
                    if (!next_c)
                        break;
                    out_buf[read_count++] = (u8)next_c;
                }
                break;
            }
            if (cur_task && (task__pending_unblocked(cur_task)))
                return -err_intr;
            if (timer_ticks__ - start_tick >= timeout_ticks)
                break;
            task__sleep(4);
        }
        return (int)read_count;
    }
    if (!is_raw)
    {
        int my_pid = cur_task ? cur_task->pid_ : 0;
        irq_flags_t cf;
        spin_lock_irqsave(&canon_lock__, &cf);
        while (is_canon_busy__)
        {
            int owner_pid = canon_owner_pid__;
            if (owner_pid > 0 && owner_pid != my_pid)
            {
                spin_unlock_irqrestore(&canon_lock__, cf);
                bool is_owner_live = is_task_pid_alive_unstopped(owner_pid);
                spin_lock_irqsave(&canon_lock__, &cf);
                if (!is_canon_busy__)
                    break;
                if (canon_owner_pid__ == owner_pid && !is_owner_live)
                {
                    canon_len__ = 0;
                    canon_pos__ = 0;
                    is_canon_ready__ = false;
                    break;
                }
            }
            spin_unlock_irqrestore(&canon_lock__, cf);
            if (cur_task && (task__pending_unblocked(cur_task)))
                return -err_intr;
            task__sleep(1);
            spin_lock_irqsave(&canon_lock__, &cf);
        }
        is_canon_busy__ = true;
        canon_owner_pid__ = my_pid;
        bool need_line = !is_canon_ready__;
        if (need_line)
        {
            canon_len__ = 0;
            canon_pos__ = 0;
        }
        spin_unlock_irqrestore(&canon_lock__, cf);
        if (need_line)
        {
            u8 erase_ch = console_termios__.c_cc[VERASE];
            u8 kill_ch = console_termios__.c_cc[VKILL];
            u8 werase_ch = console_termios__.c_cc[VWERASE];
            u8 eof_ch = console_termios__.c_cc[VEOF];
            while (1)
            {
                char ch = 0;
                int bres = kbd__fetch_char_block_ex(&ch);
                spin_lock_irqsave(&canon_lock__, &cf);
                if (canon_owner_pid__ != my_pid)
                {
                    while (is_canon_busy__ && canon_owner_pid__ > 0 && canon_owner_pid__ != my_pid)
                    {
                        int owner_pid = canon_owner_pid__;
                        spin_unlock_irqrestore(&canon_lock__, cf);
                        if (!is_task_pid_alive_unstopped(owner_pid))
                        {
                            spin_lock_irqsave(&canon_lock__, &cf);
                            break;
                        }
                        if (cur_task && (task__pending_unblocked(cur_task)))
                            return -err_intr;
                        task__sleep(1);
                        spin_lock_irqsave(&canon_lock__, &cf);
                    }
                    is_canon_busy__ = true;
                    canon_owner_pid__ = my_pid;
                    canon_len__ = 0;
                    canon_pos__ = 0;
                    is_canon_ready__ = false;
                }
                spin_unlock_irqrestore(&canon_lock__, cf);
                if (bres < 0)
                {
                    spin_lock_irqsave(&canon_lock__, &cf);
                    if (canon_owner_pid__ == my_pid)
                    {
                        is_canon_busy__ = false;
                        canon_owner_pid__ = 0;
                    }
                    spin_unlock_irqrestore(&canon_lock__, cf);
                    return bres;
                }
                u8 uc = (u8)ch;
                if (uc == '\b' || uc == 127 || (erase_ch && uc == erase_ch))
                {
                    canon__pop_char__();
                }
                else if (uc == 21 || (kill_ch && uc == kill_ch))
                {
                    for (;;)
                    {
                        spin_lock_irqsave(&canon_lock__, &cf);
                        bool has_more = (canon_len__ > 0);
                        spin_unlock_irqrestore(&canon_lock__, cf);
                        if (!has_more)
                            break;
                        canon__pop_char__();
                    }
                    if (is_console_echok() && !is_console_echoe() && is_console_echo())
                        term__print_char('\n');
                }
                else if (uc == 23 || (werase_ch && uc == werase_ch))
                {
                    for (;;)
                    {
                        spin_lock_irqsave(&canon_lock__, &cf);
                        bool is_ws = (canon_len__ > 0 && (canon_buf__[canon_len__ - 1] == ' ' || canon_buf__[canon_len__ - 1] == '\t'));
                        spin_unlock_irqrestore(&canon_lock__, cf);
                        if (!is_ws)
                            break;
                        canon__pop_char__();
                    }
                    for (;;)
                    {
                        spin_lock_irqsave(&canon_lock__, &cf);
                        bool is_word = (canon_len__ > 0 && canon_buf__[canon_len__ - 1] != ' ' && canon_buf__[canon_len__ - 1] != '\t');
                        spin_unlock_irqrestore(&canon_lock__, cf);
                        if (!is_word)
                            break;
                        canon__pop_char__();
                    }
                }
                else if (eof_ch && uc == eof_ch)
                {
                    spin_lock_irqsave(&canon_lock__, &cf);
                    is_canon_ready__ = true;
                    spin_unlock_irqrestore(&canon_lock__, cf);
                    break;
                }
                else if (uc == '\n' || uc == '\r')
                {
                    u8 store = (uc == '\r' && is_console_icrnl()) ? '\n' : uc;
                    spin_lock_irqsave(&canon_lock__, &cf);
                    if (canon_len__ < (int)sizeof(canon_buf__))
                    {
                        canon_echoed__[canon_len__] = 0;
                        canon_buf__[canon_len__++] = store;
                    }
                    is_canon_ready__ = true;
                    spin_unlock_irqrestore(&canon_lock__, cf);
                    if (is_console_echo() || is_console_echonl())
                        term__print_char('\n');
                    break;
                }
                else
                {
                    bool echoed = false;
                    bool should_echo = is_console_echo() && (uc >= 32 || uc == '\t');
                    bool can_store = false;
                    spin_lock_irqsave(&canon_lock__, &cf);
                    if (canon_len__ < (int)sizeof(canon_buf__) - 1)
                    {
                        can_store = true;
                        echoed = should_echo;
                        canon_echoed__[canon_len__] = echoed ? 1 : 0;
                        canon_buf__[canon_len__++] = uc;
                    }
                    spin_unlock_irqrestore(&canon_lock__, cf);
                    if (can_store && echoed)
                        term__print_char((char)uc);
                }
            }
        }
        spin_lock_irqsave(&canon_lock__, &cf);
        int avail = canon_len__ - canon_pos__;
        if (avail > 0)
        {
            int to_copy = avail < (int)count ? avail : (int)count;
            memcpy(out_buf, canon_buf__ + canon_pos__, (usize)to_copy);
            canon_pos__ += to_copy;
            read_count = (u32)to_copy;
        }
        if (canon_pos__ >= canon_len__)
        {
            canon_len__ = 0;
            canon_pos__ = 0;
            is_canon_ready__ = false;
        }
        if (canon_owner_pid__ == my_pid)
        {
            is_canon_busy__ = false;
            canon_owner_pid__ = 0;
        }
        spin_unlock_irqrestore(&canon_lock__, cf);
        return (int)read_count;
    }
    char first_c = 0;
    int f_res = kbd__fetch_char_block_ex(&first_c);
    if (f_res < 0)
        return f_res;
    out_buf[read_count++] = (u8)first_c;
    while (read_count < count)
    {
        char next_c = kbd__fetch_char();
        if (!next_c)
            break;
        out_buf[read_count++] = (u8)next_c;
    }
    return (int)read_count;
}
void term__serial_puts(const char *s)
{
    if (!s || !has_serial_uart__)
        return;
    bool do_onlcr = is_console_onlcr();
    char prev = 0;
    int poll_cnt = 0;
    while (*s)
    {
        if (is_console_output_paused())
            console__wait_unpaused();
        irq_flags_t flags;
        spin_lock_irqsave(&serial_lock__, &flags);
        serial__wait_thre_unlocked__();
        int burst = 0;
        while (*s && burst < 16)
        {
            if (do_onlcr && *s == '\n' && prev != '\r')
            {
                outb(0x3F8, '\r');
                burst++;
                if (burst >= 16)
                {
                    prev = '\r';
                    break;
                }
            }
            prev = *s;
            outb(0x3F8, (u8)(*s++));
            burst++;
        }
        spin_unlock_irqrestore(&serial_lock__, flags);
        if ((++poll_cnt & 15) == 0)
            console__poll_serial();
    }
}

// end