// cmd_common.h
// last updated: 06/12/2026
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <ini.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_policy.h"
static inline enum cmd_path_divisor cmd__path_divisor(void)
{
    const char *env = getenv("TRIESTA_PATH_DIVISOR");
    enum cmd_path_divisor div = CMD_DIV_HYBRID;
    if (env && cmd__parse_path_divisor(env, &div))
        return div;
    return CMD_DIV_HYBRID;
}
static inline enum cmd_path_display cmd__path_display(void)
{
    enum cmd_path_divisor div = cmd__path_divisor();
    if (div == CMD_DIV_SLASH)
        return CMD_DISP_POSIX;
    if (div == CMD_DIV_BACKSLASH)
        return CMD_DISP_DOS;
    const char *env = getenv("TRIESTA_PATH_DISPLAY");
    enum cmd_path_display disp = CMD_DISP_DOS;
    if (env && cmd__parse_path_display(env, &disp))
        return disp;
    return CMD_DISP_DOS;
}
static inline bool cmd__allow_slash_flags(void)
{
    return cmd__path_divisor() != CMD_DIV_SLASH;
}
static inline bool cmd__is_slash_switch_token(const char *arg)
{
    if (!arg || arg[0] != '/' || arg[1] == '\0')
        return false;
    if (strchr(arg + 1, '/') != NULL || strchr(arg + 1, '\\') != NULL)
        return false;
    enum cmd_path_divisor div = cmd__path_divisor();
    if (div == CMD_DIV_SLASH)
        return false;
    if (div == CMD_DIV_BACKSLASH)
        return true;
    if (arg[1] == '?' && arg[2] == '\0')
        return true;
#ifdef CMD_NO_FS_PROBE
    return cmd__is_slash_switch_token_ex(arg, div, false);
#else
    struct stat st;
    return cmd__is_slash_switch_token_ex(arg, div, lstat(arg, &st) == 0);
#endif
}
static inline bool cmd__match_slash(const char *arg, const char *name)
{
    if (!arg || !name || arg[0] != '/')
        return false;
    if (strcmp(arg + 1, name) != 0)
        return false;
    return cmd__is_slash_switch_token(arg);
}
static inline bool cmd__match_slash_ci(const char *arg, const char *name)
{
    if (!arg || !name || arg[0] != '/')
        return false;
    if (!cmd__ascii_eq_ci(arg + 1, name))
        return false;
    return cmd__is_slash_switch_token(arg);
}
static inline bool cmd__fmt_cwd(char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
        return false;
    if (cmd__path_display() == CMD_DISP_POSIX)
        return getcwd(out_buf, cap) != NULL;
    return __triesta_getcwd_win(out_buf, cap) != NULL;
}
static inline bool is_path_sep(char c)
{
    return c == '/' || c == '\\';
}
static inline bool is_help_flag(const char *arg)
{
    if (!arg)
        return false;
    if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0)
        return true;
    if (arg[0] == '/' && (strcmp(arg + 1, "?") == 0 || cmd__ascii_eq_ci(arg + 1, "h") || cmd__ascii_eq_ci(arg + 1, "help")))
        return cmd__is_slash_switch_token(arg);
    return false;
}
static inline bool is_switch_or_flag(const char *arg)
{
    if (!arg || !arg[0])
        return false;
    if (arg[0] == '-' && arg[1] != '\0')
        return true;
    return cmd__is_slash_switch_token(arg);
}
static inline bool is_leap_year(u32 year) { return year % 4U == 0U && (year % 100U != 0U || year % 400U == 0U); }
static inline void cmd__join_path(char *out_buf, usize cap, const char *base, const char *name)
{
    if (!out_buf || cap == 0)
    {
        return;
    }
    if (!base || !base[0])
    {
        snprintf(out_buf, cap, "%s", name ? name : "");
        return;
    }
    if (!name || !name[0])
    {
        snprintf(out_buf, cap, "%s", base);
        return;
    }
    usize blen = strlen(base);
    if (blen > 0 && is_path_sep(base[blen - 1]))
    {
        snprintf(out_buf, cap, "%s%s", base, name);
    }
    else if (blen == 2 && base[1] == ':')
    {
        snprintf(out_buf, cap, "%s\\%s", base, name);
    }
    else
    {
        char sep = (strchr(base, '\\') != NULL) ? '\\' : ((strchr(base, '/') != NULL) ? '/' : (cmd__path_display() == CMD_DISP_POSIX ? '/' : '\\'));
        snprintf(out_buf, cap, "%s%c%s", base, sep, name);
    }
}
static inline void cmd__uid_to_name(u32 uid, char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
    {
        return;
    }
    struct passwd *pw = getpwuid((uid_t)uid);
    if (pw && pw->pw_name && pw->pw_name[0])
    {
        snprintf(out_buf, cap, "%s", pw->pw_name);
        return;
    }
    if (uid == 0)
    {
        snprintf(out_buf, cap, "root");
    }
    else
    {
        snprintf(out_buf, cap, "%u", uid);
    }
}
static inline void cmd__gid_to_name(u32 gid, char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
    {
        return;
    }
    if (gid == 5)
    {
        snprintf(out_buf, cap, "tty");
        return;
    }
    cmd__uid_to_name(gid, out_buf, cap);
}
static inline int cmd__grp_uid(const char *str, u32 *out_uid)
{
    if (!str || !*str || !out_uid)
    {
        return -err_inval;
    }
    bool all_digits = true;
    for (int i = 0; str[i]; i++)
    {
        if (str[i] < '0' || str[i] > '9')
        {
            all_digits = false;
            break;
        }
    }
    if (all_digits)
    {
        *out_uid = (u32)atoi(str);
        return 0;
    }
    struct passwd *pw = getpwnam(str);
    if (pw)
    {
        *out_uid = (u32)pw->pw_uid;
        return 0;
    }
    return -err_noent;
}
static inline int cmd__grp_gid(const char *str, u32 *out_gid)
{
    if (!str || !*str || !out_gid)
    {
        return -err_inval;
    }
    if (strcmp(str, "tty") == 0)
    {
        *out_gid = 5;
        return 0;
    }
    return cmd__grp_uid(str, out_gid);
}
static inline void cmd__fmt_mode(u32 mode, bool is_dir, char *out_mode)
{
    if (S_ISDIR(mode) || is_dir)
    {
        out_mode[0] = 'd';
    }
    else if (S_ISCHR(mode))
    {
        out_mode[0] = 'c';
    }
    else if (S_ISBLK(mode))
    {
        out_mode[0] = 'b';
    }
    else if (S_ISFIFO(mode))
    {
        out_mode[0] = 'p';
    }
    else if (S_ISLNK(mode))
    {
        out_mode[0] = 'l';
    }
    else if (S_ISSOCK(mode))
    {
        out_mode[0] = 's';
    }
    else
    {
        out_mode[0] = '-';
    }
    out_mode[1] = (mode & 0400) ? 'r' : '-';
    out_mode[2] = (mode & 0200) ? 'w' : '-';
    out_mode[3] = (mode & 04000) ? ((mode & 0100) ? 's' : 'S') : ((mode & 0100) ? 'x' : '-');
    out_mode[4] = (mode & 0040) ? 'r' : '-';
    out_mode[5] = (mode & 0020) ? 'w' : '-';
    out_mode[6] = (mode & 02000) ? ((mode & 0010) ? 's' : 'S') : ((mode & 0010) ? 'x' : '-');
    out_mode[7] = (mode & 0004) ? 'r' : '-';
    out_mode[8] = (mode & 0002) ? 'w' : '-';
    out_mode[9] = (mode & 01000) ? ((mode & 0001) ? 't' : 'T') : ((mode & 0001) ? 'x' : '-');
    out_mode[10] = '\0';
}
static inline void cmd__fmt_flags_short(u32 fl, char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
    {
        return;
    }
    static const struct
    {
        u32 bit_;
        char ch_;
    } map[] = {{TRIESTA_FL_READONLY, 'R'}, {TRIESTA_FL_IMMUTABLE, 'I'}, {TRIESTA_FL_APPEND, 'A'}, {TRIESTA_FL_HIDDEN, 'H'}, {TRIESTA_FL_SYSTEM, 'S'}, {TRIESTA_FL_NODUMP, 'D'}};
    usize pos = 0;
    for (usize i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        if ((fl & map[i].bit_) && pos + 1 < cap)
        {
            out_buf[pos++] = map[i].ch_;
        }
    }
    if (pos == 0 && pos + 1 < cap)
    {
        out_buf[pos++] = '-';
    }
    out_buf[pos] = '\0';
}
static inline void cmd__fmt_flags_long(u32 fl, char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
    {
        return;
    }
    out_buf[0] = '\0';
    static const struct
    {
        u32 bit_;
        const char *name_;
    } defs[] = {{TRIESTA_FL_READONLY, "readonly"}, {TRIESTA_FL_IMMUTABLE, "immutable"}, {TRIESTA_FL_APPEND, "append"}, {TRIESTA_FL_HIDDEN, "hidden"}, {TRIESTA_FL_SYSTEM, "system"}, {TRIESTA_FL_NODUMP, "nodump"}};
    bool is_first = true;
    for (usize i = 0; i < sizeof(defs) / sizeof(defs[0]); i++)
    {
        if (fl & defs[i].bit_)
        {
            usize cur = strlen(out_buf);
            snprintf(out_buf + cur, cap - cur, "%s%s", is_first ? "" : ", ", defs[i].name_);
            is_first = false;
        }
    }
    if (is_first)
    {
        snprintf(out_buf, cap, "none");
    }
}
static inline void cmd__fmt_unix_time(u32 ts, char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
    {
        return;
    }
    if (ts == 0)
    {
        snprintf(out_buf, cap, "n/a");
        return;
    }
    u32 sec = ts % 60U;
    ts /= 60U;
    u32 min = ts % 60U;
    ts /= 60U;
    u32 hr = ts % 24U;
    u32 days = ts / 24U;
    u32 year = 1970U;
    while (true)
    {
        u32 yd = 365U + (is_leap_year(year) ? 1U : 0U);
        if (days < yd)
        {
            break;
        }
        days -= yd;
        year++;
    }
    static const u32 md[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    u32 mon = 0;
    u32 leap = is_leap_year(year) ? 1U : 0U;
    while (mon < 12)
    {
        u32 d = md[mon] + ((mon == 1U) ? leap : 0U);
        if (days < d)
        {
            break;
        }
        days -= d;
        mon++;
    }
    snprintf(out_buf, cap, "%04u-%02u-%02u %02u:%02u:%02u UTC", year, mon + 1U, days + 1U, hr, min, sec);
}
static inline int cmd__read_password(char *out_buf, usize max_len)
{
    if (!out_buf || max_len == 0)
    {
        return -err_inval;
    }
    fflush(stdout);
    struct termios orig_term;
    bool has_tty = isatty(0) && tcgetattr(0, &orig_term) == 0;
    if (has_tty)
    {
        struct termios raw = orig_term;
        raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ECHOE | ECHOK | ISIG);
        raw.c_iflag &= ~(tcflag_t)(ICRNL);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(0, TCSANOW, &raw);
    }
    usize idx = 0;
    bool is_aborted = false;
    bool has_pending = false;
    u8 pending_ch = 0;
    while (true)
    {
        u8 uc = 0;
        if (has_pending)
        {
            uc = pending_ch;
            has_pending = false;
        }
        else
        {
            int r = read(0, &uc, 1);
            if (r <= 0)
            {
                is_aborted = true;
                break;
            }
        }
        if (uc == '\r' || uc == '\n')
        {
            write(1, "\n", 1);
            break;
        }
        if (uc == 3)
        {
            write(1, "^C\n", 3);
            is_aborted = true;
            break;
        }
        if (uc == '\033')
        {
            u8 next = 0;
            if (has_tty)
            {
                struct pollfd pfd = {0, POLLIN, 0};
                if (poll(&pfd, 1, 25) <= 0 || !(pfd.revents & POLLIN))
                    continue;
            }
            if (read(0, &next, 1) > 0)
            {
                if (next == '[')
                {
                    while (true)
                    {
                        u8 ch = 0;
                        if (has_tty)
                        {
                            struct pollfd pfd = {0, POLLIN, 0};
                            if (poll(&pfd, 1, 25) <= 0 || !(pfd.revents & POLLIN))
                                break;
                        }
                        if (read(0, &ch, 1) <= 0)
                        {
                            break;
                        }
                        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '~')
                        {
                            break;
                        }
                    }
                }
                else if (next == 'O')
                {
                    u8 ch = 0;
                    if (has_tty)
                    {
                        struct pollfd pfd = {0, POLLIN, 0};
                        if (poll(&pfd, 1, 25) <= 0 || !(pfd.revents & POLLIN))
                            continue;
                    }
                    read(0, &ch, 1);
                }
                else
                {
                    pending_ch = next;
                    has_pending = true;
                }
            }
            continue;
        }
        if (uc == 23 || uc == 31 || uc == 21)
        {
            while (idx > 0)
            {
                idx--;
                write(1, "\b \b", 3);
            }
        }
        else if (uc == '\b' || uc == 127)
        {
            if (idx > 0)
            {
                idx--;
                write(1, "\b \b", 3);
            }
        }
        else if (uc >= 32 && uc <= 126)
        {
            if (idx < max_len - 1)
            {
                out_buf[idx++] = (char)uc;
                write(1, "*", 1);
            }
        }
    }
    if (has_tty)
    {
        tcsetattr(0, TCSANOW, &orig_term);
    }
    if (is_aborted)
    {
        explicit_bzero(out_buf, max_len);
        return -err_io;
    }
    out_buf[idx] = '\0';
    return 0;
}

#define CMD_ARRAY_LEN(arr) (sizeof(arr) / sizeof((arr)[0]))
struct cmd_opt_doc
{
    const char *flags_;
    const char *desc_;
};
struct cmd_help_spec
{
    const char *cmd_name_;
    const char *const *usage_lines_;
    usize usage_cnt_;
    const struct cmd_opt_doc *opts_;
    usize opt_cnt_;
};
static inline const char *cmd__fmt_errno(int err, char *buf, usize cap)
{
    const char *raw = strerror(err);
    if (!buf || cap == 0)
        return raw ? raw : "unknown error";
    snprintf(buf, cap, "%s", raw ? raw : "unknown error");
    if (buf[0] >= 'A' && buf[0] <= 'Z')
        buf[0] = (char)(buf[0] + ('a' - 'A'));
    usize len = strlen(buf);
    if (len > 0 && buf[len - 1] == '.')
        buf[len - 1] = '\0';
    return buf;
}
static inline bool cmd__fmt_help_flags(const char *raw, char *out, usize cap)
{
    return cmd__fmt_help_flags_ex(raw, cmd__allow_slash_flags(), out, (size_t)cap);
}
static inline void cmd__print_help(const struct cmd_help_spec *spec)
{
    if (!spec)
        return;
    char cwd_buf[256];
    if (!cmd__fmt_cwd(cwd_buf, sizeof(cwd_buf)) || cwd_buf[0] == '\0')
    {
        cwd_buf[0] = '?';
        cwd_buf[1] = '\0';
    }
    const char *name = spec->cmd_name_ ? spec->cmd_name_ : "";
    printf("cmd name: %s\n", name);
    printf("cwd: %s\n", cwd_buf);
    printf("note: said command was coded natively for Triesta\n");
    printf("      and is not a part of GNU Binutils\n\n");
    if (spec->usage_lines_ && spec->usage_cnt_ > 0)
    {
        printf("usage: %s\n", spec->usage_lines_[0]);
        for (usize i = 1; i < spec->usage_cnt_; i++)
            printf("       %s\n", spec->usage_lines_[i]);
    }
    else
        printf("usage: %s\n", name);
    printf("\noptions:\n");
    if (spec->opts_ && spec->opt_cnt_ > 0)
    {
        usize col_w = 24;
        char fbuf[128];
        for (usize i = 0; i < spec->opt_cnt_; i++)
        {
            if (!cmd__fmt_help_flags(spec->opts_[i].flags_, fbuf, sizeof(fbuf)))
                continue;
            usize flen = strlen(fbuf);
            if (flen + 4 > col_w)
                col_w = flen + 4;
        }
        if (col_w > 44)
            col_w = 44;
        bool printed_any = false;
        for (usize i = 0; i < spec->opt_cnt_; i++)
        {
            if (!cmd__fmt_help_flags(spec->opts_[i].flags_, fbuf, sizeof(fbuf)))
                continue;
            const char *d = spec->opts_[i].desc_ ? spec->opts_[i].desc_ : "";
            usize flen = strlen(fbuf);
            printf("      %s", fbuf);
            if (flen + 1 < col_w)
            {
                for (usize s = flen; s < col_w; s++)
                    putchar(' ');
            }
            else
                printf("    ");
            printf("%s\n", d);
            printed_any = true;
        }
        if (!printed_any)
            printf("      none\n");
    }
    else
        printf("      none\n");
    printf("\n");
}
static inline void cmd__tty_gap(void)
{
    if (isatty(1))
        putchar('\n');
}
static inline void cmd__vprint_msg(FILE *stream, const char *cmd, const char *fmt, va_list ap, bool blank_after)
{
    if (cmd && cmd[0])
        fprintf(stream, "%s: ", cmd);
    vfprintf(stream, fmt, ap);
    fputc('\n', stream);
    if (blank_after)
        fputc('\n', stream);
}
static inline void cmd__err(const char *cmd, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    cmd__vprint_msg(stderr, cmd, fmt, ap, true);
    va_end(ap);
}
static inline void cmd__err_line(const char *cmd, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    cmd__vprint_msg(stderr, cmd, fmt, ap, false);
    va_end(ap);
}
static inline void cmd__err_errno(const char *cmd, int err, const char *fmt, ...)
{
    if (cmd && cmd[0])
        fprintf(stderr, "%s: ", cmd);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    char ebuf[96];
    fprintf(stderr, ": %s\n\n", cmd__fmt_errno(err, ebuf, sizeof(ebuf)));
}
static inline void cmd__err_errno_line(const char *cmd, int err, const char *fmt, ...)
{
    if (cmd && cmd[0])
        fprintf(stderr, "%s: ", cmd);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    char ebuf[96];
    fprintf(stderr, ": %s\n", cmd__fmt_errno(err, ebuf, sizeof(ebuf)));
}
static inline void cmd__usage_err(const char *cmd, const char *msg)
{
    fprintf(stderr, "%s: %s\n", cmd, msg);
    fprintf(stderr, "%s: try '%s /?' for usage information\n\n", cmd, cmd);
}
static inline void cmd__info(const char *cmd, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    cmd__vprint_msg(stdout, cmd, fmt, ap, true);
    va_end(ap);
}
static inline void cmd__info_line(const char *cmd, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    cmd__vprint_msg(stdout, cmd, fmt, ap, false);
    va_end(ap);
}
#define CMD_MAX_WALK_DEPTH 64
struct cmd_dir_guard
{
    u32 dev_[CMD_MAX_WALK_DEPTH];
    u32 ino_[CMD_MAX_WALK_DEPTH];
    int depth_;
};
static inline void cmd__walk_init(struct cmd_dir_guard *g)
{
    if (g)
        g->depth_ = 0;
}
static inline bool cmd__is_drives_root_dir(const char *path)
{
    if (!path || !path[0])
        return false;
    char rp[256];
    const char *src = realpath(path, rp) ? rp : path;
    char norm[256];
    int n = 0;
    for (int i = 0; src[i] && n < (int)sizeof(norm) - 1; i++)
    {
        char c = src[i];
        if (c == '\\')
            c = '/';
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        if (n > 0 && c == '/' && norm[n - 1] == '/')
            continue;
        norm[n++] = c;
    }
    while (n > 1 && norm[n - 1] == '/')
        n--;
    norm[n] = '\0';
    return strcmp(norm, "/system/drives") == 0 || strcmp(norm, "c:/system/drives") == 0 || strcmp(norm, "/mnt") == 0;
}
static inline bool cmd__walk_enter(struct cmd_dir_guard *g, const char *path, bool allow_symlink_root)
{
    if (!g || !path || g->depth_ >= CMD_MAX_WALK_DEPTH)
        return false;
    struct stat st;
    if (lstat(path, &st) != 0)
        return false;
    if (S_ISLNK(st.mode) && !allow_symlink_root)
        return false;
    if (!(st.is_dir || S_ISDIR(st.mode)))
        return false;
    if (st.st_dev != 0 && st.st_ino != 0)
    {
        for (int i = 0; i < g->depth_; i++)
        {
            if (g->dev_[i] == st.st_dev && g->ino_[i] == st.st_ino)
                return false;
        }
    }
    g->dev_[g->depth_] = st.st_dev;
    g->ino_[g->depth_] = st.st_ino;
    g->depth_++;
    return true;
}
static inline void cmd__walk_leave(struct cmd_dir_guard *g)
{
    if (g && g->depth_ > 0)
        g->depth_--;
}
static inline struct tin_dirent *cmd__alloc_readdir(const char *cmd, const char *path, int cap, int *out_count, int *out_err)
{
    struct tin_dirent *entries = (struct tin_dirent *)malloc(sizeof(struct tin_dirent) * (usize)cap);
    if (!entries)
    {
        cmd__err_errno_line(cmd, ENOMEM, "cannot read directory '%s'", path);
        if (out_err)
            *out_err = 1;
        if (out_count)
            *out_count = -1;
        return NULL;
    }
    int count = triesta_readdir(path, entries, cap);
    if (count < 0)
    {
        cmd__err_errno_line(cmd, errno, "cannot read directory '%s'", path);
        free(entries);
        if (out_err)
            *out_err = 1;
        if (out_count)
            *out_count = -1;
        return NULL;
    }
    if (out_count)
        *out_count = count;
    return entries;
}
static inline int cmd__request_power_state(bool is_reboot)
{
    if (geteuid() != 0)
    {
        errno = EPERM;
        return -1;
    }
    int my_pid = getpid();
    char reply_path[96];
    snprintf(reply_path, sizeof(reply_path), "/System/IPC/asi.reply.%d", my_pid);
    unlink(reply_path);
    int fd = open("/System/IPC/asi.ctrl", O_WRONLY | O_APPEND, 0600);
    if (fd >= 0)
    {
        char msg[64];
        int mlen = snprintf(msg, sizeof(msg), "%d:%s\n", my_pid, is_reboot ? "REBOOT" : "SHUTDOWN");
        if (mlen > 0 && write(fd, msg, (usize)mlen) == mlen)
        {
            close(fd);
            kill(1, SIGHUP);
            bool got_ack = false;
            for (int i = 0; i < 60; i++)
            {
                usleep(20000);
                int rfd = open(reply_path, O_RDONLY);
                if (rfd >= 0)
                {
                    close(rfd);
                    unlink(reply_path);
                    got_ack = true;
                    break;
                }
            }
            if (got_ack)
            {
                usleep(3500000);
                return is_reboot ? reboot() : poweroff();
            }
        }
        else
        {
            close(fd);
        }
    }
    return is_reboot ? reboot() : poweroff();
}

// end