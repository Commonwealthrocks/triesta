// protocol.c
// last updated: 17/11/2026
#include "telnetd.h"
static int lookahead_char__ = -1;
struct winsize session_ws__ = {25, 80, 0, 0};
void telnet__send_iac(int sock, u8 cmd, u8 opt)
{
    u8 seq[3] = {TELNET_IAC, cmd, opt};
    send(sock, seq, 3, 0);
}
void telnet__init_session(int sock)
{
    lookahead_char__ = -1;
    // enable character mode and handle echo on server side
    telnet__send_iac(sock, TELNET_WILL, TELOPT_ECHO);
    telnet__send_iac(sock, TELNET_WILL, TELOPT_SGA);
    telnet__send_iac(sock, TELNET_DO, TELOPT_SGA);
    telnet__send_iac(sock, TELNET_DO, TELOPT_NAWS);
}
int telnet__send(int sock, const void *buf, int len)
{
    if (!buf || len <= 0)
        return 0;
    return (int)send(sock, buf, (unsigned long)len, 0);
}
int telnet__send_str(int sock, const char *str)
{
    if (!str)
        return 0;
    return telnet__send(sock, str, (int)strlen(str));
}
int telnet__read_char(int sock)
{
    if (lookahead_char__ >= 0)
    {
        int c = lookahead_char__;
        lookahead_char__ = -1;
        return c;
    }
    u8 ch = 0;
    for (;;)
    {
        i64 rx = recv(sock, &ch, 1, 0);
        if (rx <= 0)
            return -1;
        if (ch == TELNET_IAC)
        {
            u8 cmd = 0;
            if (recv(sock, &cmd, 1, 0) <= 0)
                return -1;
            if (cmd == TELNET_IAC)
                return 255;
            if (cmd == TELNET_DO || cmd == TELNET_DONT || cmd == TELNET_WILL || cmd == TELNET_WONT)
            {
                u8 opt = 0;
                if (recv(sock, &opt, 1, 0) <= 0)
                    return -1;
                if (cmd == TELNET_DO)
                {
                    if (opt == TELOPT_ECHO || opt == TELOPT_SGA)
                        telnet__send_iac(sock, TELNET_WILL, opt);
                    else
                        telnet__send_iac(sock, TELNET_WONT, opt);
                }
                else if (cmd == TELNET_WILL)
                {
                    if (opt == TELOPT_SGA || opt == TELOPT_NAWS)
                        telnet__send_iac(sock, TELNET_DO, opt);
                    else
                        telnet__send_iac(sock, TELNET_DONT, opt);
                }
                continue;
            }
            if (cmd == TELNET_SB)
            {
                u8 sub_opt = 0;
                if (recv(sock, &sub_opt, 1, 0) <= 0)
                    return -1;
                if (sub_opt == TELOPT_NAWS)
                {
                    u8 naws_buf[4];
                    int r_naws = 0;
                    while (r_naws < 4)
                    {
                        i64 r = recv(sock, naws_buf + r_naws, (unsigned long)(4 - r_naws), 0);
                        if (r <= 0)
                            return -1;
                        r_naws += (int)r;
                    }
                    u16 cols = ((u16)naws_buf[0] << 8) | naws_buf[1];
                    u16 rows = ((u16)naws_buf[2] << 8) | naws_buf[3];
                    if (cols > 0 && rows > 0)
                    {
                        session_ws__.ws_col = cols;
                        session_ws__.ws_row = rows;
                    }
                }
                for (;;)
                {
                    u8 sub_ch = 0;
                    if (recv(sock, &sub_ch, 1, 0) <= 0)
                        return -1;
                    if (sub_ch == TELNET_SE)
                        break;
                }
                continue;
            }
            continue;
        }
        return (int)ch;
    }
}
int telnet__read_line(int sock, char *out_buf, int max_len, bool is_echo)
{
    if (!out_buf || max_len <= 1)
        return -err_inval;
    int idx = 0;
    for (;;)
    {
        int c = telnet__read_char(sock);
        if (c < 0)
            return -err_io;
        if (c == '\r')
        {
            u8 next = 0;
            i64 nrx = recv(sock, &next, 1, MSG_DONTWAIT);
            if (nrx > 0 && next != '\n' && next != '\0')
                lookahead_char__ = (int)next;
            telnet__send_str(sock, "\r\n");
            break;
        }
        if (c == '\n')
        {
            telnet__send_str(sock, "\r\n");
            break;
        }
        if (c == 0x7F || c == '\b')
        {
            if (idx > 0)
            {
                idx--;
                if (is_echo)
                    telnet__send_str(sock, "\b \b");
            }
            continue;
        }
        if (c == 0x03)
        {
            telnet__send_str(sock, "^C\r\n");
            out_buf[0] = '\0';
            return 0;
        }
        if (c >= 32 && c <= 126 && idx < max_len - 1)
        {
            out_buf[idx++] = (char)c;
            if (is_echo)
            {
                char out[2] = {(char)c, '\0'};
                telnet__send_str(sock, out);
            }
        }
    }
    out_buf[idx] = '\0';
    return idx;
}

// end