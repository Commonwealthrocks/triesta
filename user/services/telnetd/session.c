// session.c
// last updated: 26/12/2026
#include "telnetd.h"
#include <ini.h>
#include <sys/wait.h>
static void sanitize_session_env(const char *username, const char *home_dir)
{
    int guard = 0;
    while (environ && environ[0] && guard++ < 256)
    {
        const char *eq = strchr(environ[0], '=');
        if (!eq)
            break;
        char kbuf[128];
        usize klen = (usize)(eq - environ[0]);
        if (klen >= sizeof(kbuf))
            klen = sizeof(kbuf) - 1;
        memcpy(kbuf, environ[0], klen);
        kbuf[klen] = '\0';
        if (unsetenv(kbuf) != 0)
            break;
    }
    setenv("PATH", "/System/Commands:/usr/bin:/bin", 1);
    setenv("HOME", home_dir, 1);
    setenv("USER", username, 1);
    setenv("TERM", "xterm-256color", 1);
    setenv("SHELL", "/System/shell.elf", 1);
}
void telnet__run_session(int client_sock, const char *username, int uid)
{
    int gid = ini_get_int("/System/Configuration/users.ini", username, "gid", uid, 0, 65535);
    gid_t g = (gid_t)gid;
    if (setgroups(1, &g) != 0 || setgid((gid_t)gid) != 0 || setuser(uid, username) != 0)
    {
        telnet__send_str(client_sock, "telnetd: failed to drop privileges\r\n");
        return;
    }
    char home_dir[128];
    if (uid == 0)
        strcpy(home_dir, "/");
    else
        snprintf(home_dir, sizeof(home_dir), "/Users/%s", username);
    chdir(home_dir);
    telnet__send_str(client_sock, "\r\n");
    telnet__send_str(client_sock, "--\r\n");
    telnet__send_str(client_sock, "  v0.2.0\r\n");
    telnet__send_str(client_sock, "  connected to remote terminal daemon (telnetd)\r\n");
    telnet__send_str(client_sock, "--\r\n\r\n");
    int master_fd = -1;
    int slave_fd = -1;
    struct winsize ws = session_ws__;
    if (ws.ws_row == 0)
        ws.ws_row = 25;
    if (ws.ws_col == 0)
        ws.ws_col = 80;
    if (openpty(&master_fd, &slave_fd, NULL, NULL, &ws) < 0)
    {
        telnet__send_str(client_sock, "telnetd: failed to allocate PTY\r\n");
        return;
    }
    fcntl(client_sock, F_SETFD, FD_CLOEXEC);
    fcntl(master_fd, F_SETFD, FD_CLOEXEC);
    fcntl(slave_fd, F_SETFD, FD_CLOEXEC);
    sanitize_session_env(username, home_dir);
    int save0 = fcntl(0, F_DUPFD_CLOEXEC, 64);
    int save1 = fcntl(1, F_DUPFD_CLOEXEC, 64);
    int save2 = fcntl(2, F_DUPFD_CLOEXEC, 64);
    dup2(slave_fd, 0);
    dup2(slave_fd, 1);
    dup2(slave_fd, 2);
    char cmdline[64];
    snprintf(cmdline, sizeof(cmdline), "shell -u %s", username);
    int child_pid = spawn("/System/shell.elf", cmdline);
    if (save0 >= 0)
    {
        dup2(save0, 0);
        close(save0);
    }
    else
    {
        close(0);
    }
    if (save1 >= 0)
    {
        dup2(save1, 1);
        close(save1);
    }
    else
    {
        close(1);
    }
    if (save2 >= 0)
    {
        dup2(save2, 2);
        close(save2);
    }
    else
    {
        close(2);
    }
    close(slave_fd);
    if (child_pid <= 0)
    {
        close(master_fd);
        telnet__send_str(client_sock, "telnetd: failed to spawn /System/shell.elf\r\n");
        return;
    }
    char net_buf[4096];
    char pty_buf[4096];
    for (;;)
    {
        struct pollfd pfds[2];
        pfds[0].fd = client_sock;
        pfds[0].events = POLLIN;
        pfds[0].revents = 0;
        pfds[1].fd = master_fd;
        pfds[1].events = POLLIN;
        pfds[1].revents = 0;
        (void)poll(pfds, 2, 100);
        i64 rx = recv(client_sock, net_buf, sizeof(net_buf), MSG_DONTWAIT);
        if (rx > 0)
        {
            char out_buf[4096];
            int out_len = 0;
            for (int i = 0; i < rx; i++)
            {
                u8 c = (u8)net_buf[i];
                if (c == TELNET_IAC)
                {
                    if (i + 1 < rx)
                    {
                        u8 cmd = (u8)net_buf[++i];
                        if (cmd == TELNET_DO || cmd == TELNET_DONT || cmd == TELNET_WILL || cmd == TELNET_WONT)
                        {
                            if (i + 1 < rx)
                                i++;
                        }
                        else if (cmd == TELNET_SB)
                        {
                            if (i + 5 < rx && (u8)net_buf[i + 1] == TELOPT_NAWS)
                            {
                                u16 cols = ((u8)net_buf[i + 2] << 8) | (u8)net_buf[i + 3];
                                u16 rows = ((u8)net_buf[i + 4] << 8) | (u8)net_buf[i + 5];
                                if (cols > 0 && rows > 0)
                                {
                                    struct winsize naws_ws;
                                    naws_ws.ws_col = cols;
                                    naws_ws.ws_row = rows;
                                    naws_ws.ws_xpixel = 0;
                                    naws_ws.ws_ypixel = 0;
                                    ioctl(master_fd, TIOCSWINSZ, &naws_ws);
                                }
                            }
                            while (i < rx)
                            {
                                if ((u8)net_buf[i] == TELNET_IAC && i + 1 < rx && (u8)net_buf[i + 1] == TELNET_SE)
                                {
                                    i++;
                                    break;
                                }
                                i++;
                            }
                        }
                    }
                    continue;
                }
                if (c == '\r')
                {
                    if (i + 1 < rx && (net_buf[i + 1] == '\0' || net_buf[i + 1] == '\n'))
                        i++;
                    out_buf[out_len++] = '\n';
                }
                else
                    out_buf[out_len++] = (char)c;
            }
            if (out_len > 0)
                write(master_fd, out_buf, (usize)out_len);
        }
        else if (rx == 0)
        {
            kill(child_pid, 9);
            break;
        }
        int n = read(master_fd, pty_buf, sizeof(pty_buf));
        if (n > 0)
        {
            telnet__send(client_sock, pty_buf, n);
        }
        else if (n == 0)
            break;
        int status = 0;
        int r = waitpid(child_pid, &status, WNOHANG);
        if (r == child_pid || r == -1)
        {
            while ((n = read(master_fd, pty_buf, sizeof(pty_buf))) > 0)
                telnet__send(client_sock, pty_buf, n);
            break;
        }
    }
    close(master_fd);
    int status = 0;
    waitpid(child_pid, &status, 0);
    setuser(0, "root");
    chdir("/");
}

// end