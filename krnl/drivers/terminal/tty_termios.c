// tty_termios.c
// last updated: 17/11/2026
#include "terminal_internal.h"
#include "drivers/keyboard.h"
#include "drivers/pty.h"
#include "drivers/video.h"
#include "core/lock.h"
#include "core/serial.h"
#include "posix/errno.h"
static struct termios console_termios__ =
    {
        .c_iflag = ICRNL | IXON,
        .c_oflag = OPOST | ONLCR,
        .c_cflag = CS8 | CREAD,
        .c_lflag = ICANON | ECHO | ECHOE | ECHOK | ISIG | IEXTEN,
        .c_cc =
            {
                [VINTR] = 3, [VQUIT] = 28, [VERASE] = 127, [VKILL] = 21, [VEOF] = 4, [VTIME] = 0, [VMIN] = 1, [VWERASE] = 23}};
static u16 serial_ws_row__ = 0;
static u16 serial_ws_col__ = 0;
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
    console_termios__ = *src;
    return 0;
}
bool is_console_raw(void)
{
    return (console_termios__.c_lflag & ICANON) == 0;
}
bool is_console_echo(void)
{
    return (console_termios__.c_lflag & ECHO) != 0;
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
bool is_console_onlcr(void)
{
    return (console_termios__.c_oflag & OPOST) != 0 && (console_termios__.c_oflag & ONLCR) != 0;
}
int console__fetch_vmin(void)
{
    return console_termios__.c_cc[VMIN];
}
int console__fetch_vtime(void)
{
    return console_termios__.c_cc[VTIME];
}
int console__fetch_winsize(struct winsize *out_ws)
{
    if (!out_ws)
        return -err_fault;
    if (is_serial_console())
    {
        out_ws->ws_row = serial_ws_row__ ? serial_ws_row__ : 24;
        out_ws->ws_col = serial_ws_col__ ? serial_ws_col__ : 80;
        out_ws->ws_xpixel = (u16)(out_ws->ws_col * 9);
        out_ws->ws_ypixel = (u16)(out_ws->ws_row * 16);
    }
    else
    {
        out_ws->ws_xpixel = (u16)SCREEN_W;
        out_ws->ws_ypixel = (u16)SCREEN_H;
        out_ws->ws_col = (u16)(SCREEN_W / 9);
        out_ws->ws_row = (u16)(SCREEN_H / 16);
    }
    return 0;
}
int console__set_winsize(const struct winsize *ws)
{
    if (!ws)
        return -err_fault;
    if (ws->ws_row > 0 && ws->ws_col > 0)
    {
        serial_ws_row__ = ws->ws_row;
        serial_ws_col__ = ws->ws_col;
    }
    return 0;
}
void term__serial_puts(const char *s)
{
    if (!s)
        return;
    bool do_onlcr = is_console_onlcr();
    char prev = 0;
    while (*s)
    {
        irq_flags_t flags;
        spin_lock_irqsave(&serial_lock__, &flags);
        int burst = 0;
        while (*s && burst < 16)
        {
            if (do_onlcr && *s == '\n' && prev != '\r')
            {
                serial__putc_unlocked__('\r');
                burst++;
            }
            prev = *s;
            serial__putc_unlocked__(*s++);
            burst++;
        }
        spin_unlock_irqrestore(&serial_lock__, flags);
        console__poll_serial();
    }
}

// end