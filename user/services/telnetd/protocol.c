// protocol.c
// last updated: 22/12/2026
#include "telnetd.h"
static int lookahead_char__ = -1;
// rfc 1143 option state tracking: 0=no, 1=want_yes / yes
static u8 local_opt__[256];
static u8 remote_opt__[256];
struct winsize session_ws__ = {25, 80, 0, 0};
static int recv_byte_tmo(int sock, u8 *out_b, int timeout_ms)
{
    struct pollfd pfd;
    pfd.fd = sock;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int pr = poll(&pfd, 1, timeout_ms);
    if (pr <= 0)
        return -1;
    i64 rx = recv(sock, out_b, 1, 0);
    return (rx == 1) ? 0 : -1;
}
void telnet__send_iac(int sock, u8 cmd, u8 opt)
{
    u8 seq[3] = {TELNET_IAC, cmd, opt};
    send(sock, seq, 3, 0);
}
void telnet__init_session(int sock)
{
    lookahead_char__ = -1;
    memset(local_opt__, 0, sizeof(local_opt__));
    memset(remote_opt__, 0, sizeof(remote_opt__));
    local_opt__[TELOPT_ECHO] = 1;
    local_opt__[TELOPT_SGA] = 1;
    remote_opt__[TELOPT_SGA] = 1;
    remote_opt__[TELOPT_NAWS] = 1;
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
        if (recv_byte_tmo(sock, &ch, TELNET_AUTH_TMO_MS) != 0)
            return -1;
        if (ch == TELNET_IAC)
        {
            u8 cmd = 0;
            if (recv_byte_tmo(sock, &cmd, TELNET_AUTH_TMO_MS) != 0)
                return -1;
            if (cmd == TELNET_IAC)
                return 255;
            if (cmd == TELNET_DO || cmd == TELNET_DONT || cmd == TELNET_WILL || cmd == TELNET_WONT)
            {
                u8 opt = 0;
                if (recv_byte_tmo(sock, &opt, TELNET_AUTH_TMO_MS) != 0)
                    return -1;
                if (cmd == TELNET_DO)
                {
                    if (opt == TELOPT_ECHO || opt == TELOPT_SGA)
                    {
                        if (!local_opt__[opt])
                        {
                            local_opt__[opt] = 1;
                            telnet__send_iac(sock, TELNET_WILL, opt);
                        }
                    }
                    else
                    {
                        local_opt__[opt] = 0;
                        telnet__send_iac(sock, TELNET_WONT, opt);
                    }
                }
                else if (cmd == TELNET_DONT)
                {
                    if (local_opt__[opt])
                    {
                        local_opt__[opt] = 0;
                        telnet__send_iac(sock, TELNET_WONT, opt);
                    }
                }
                else if (cmd == TELNET_WILL)
                {
                    if (opt == TELOPT_SGA || opt == TELOPT_NAWS)
                    {
                        if (!remote_opt__[opt])
                        {
                            remote_opt__[opt] = 1;
                            telnet__send_iac(sock, TELNET_DO, opt);
                        }
                    }
                    else
                    {
                        remote_opt__[opt] = 0;
                        telnet__send_iac(sock, TELNET_DONT, opt);
                    }
                }
                else if (cmd == TELNET_WONT)
                {
                    if (remote_opt__[opt])
                    {
                        remote_opt__[opt] = 0;
                        telnet__send_iac(sock, TELNET_DONT, opt);
                    }
                }
                continue;
            }
            if (cmd == TELNET_SB)
            {
                u8 sub_opt = 0;
                if (recv_byte_tmo(sock, &sub_opt, TELNET_AUTH_TMO_MS) != 0)
                    return -1;
                if (sub_opt == TELOPT_NAWS)
                {
                    u8 naws_buf[4];
                    for (int r_naws = 0; r_naws < 4; r_naws++)
                    {
                        if (recv_byte_tmo(sock, &naws_buf[r_naws], TELNET_AUTH_TMO_MS) != 0)
                            return -1;
                    }
                    u16 cols = ((u16)naws_buf[0] << 8) | naws_buf[1];
                    u16 rows = ((u16)naws_buf[2] << 8) | naws_buf[3];
                    if (cols > 0 && rows > 0)
                    {
                        session_ws__.ws_col = cols;
                        session_ws__.ws_row = rows;
                    }
                }
                int sub_guard = 0;
                for (;;)
                {
                    u8 sub_ch = 0;
                    if (recv_byte_tmo(sock, &sub_ch, TELNET_AUTH_TMO_MS) != 0)
                        return -1;
                    if (sub_ch == TELNET_SE || ++sub_guard > 256)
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