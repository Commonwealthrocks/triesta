// asi.c
// last updated: 20/11/2026
#include <triesta/fs.h>
#include <triesta/handle.h>
#include <triesta/io.h>
#include <triesta/path.h>
#include <triesta/proc.h>
#include <triesta/wait.h>
extern void *memcpy(void *dst, const void *src, usize n);
extern void *memset(void *dst, int c, usize n);
extern usize strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern int strncmp(const char *a, const char *b, usize n);
extern char *strcpy(char *dst, const char *src);
extern char *strncpy(char *dst, const char *src, usize n);
extern char *strchr(const char *s, int c);
#define MAX_SERVICES 16
#define ASI_CONFIG_REL "System/Configuration/asi.ini"
#define USERS_INI_REL "System/Configuration/users.ini"
#define ASI_STATUS_REL "System/Configuration/services.status"
#define ASI_CMD_REL "System/Configuration/asi.cmd"
struct service
{
    char name_[32];
    char desc_[64];
    char cmd_[256];
    char type_[16];
    char user_[32];
    bool is_enabled_;
    bool should_restart_;
    tin_handle proc_h_;
    i32 pid_;
    int restart_cnt_;
    char status_[16];
};
static struct service services__[MAX_SERVICES];
static int num_services__ = 0;
static bool is_quiet_boot__ = true;
static const tin_startinfo *si__ = (const tin_startinfo *)0;
static tin_handle root_h__ = TIN_HANDLE_INVALID;
static void asi_print(const char *s)
{
    if (!si__ || si__->slots_[1] == TIN_HANDLE_INVALID || !s)
        return;
    usize out_n = 0;
    tin_io_write(si__->slots_[1], s, strlen(s), &out_n);
}
static void fmt_u32(char **p, char *end, u32 v)
{
    char tmp[16];
    int n = 0;
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0 && n < 15)
    {
        tmp[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    }
    while (n > 0 && *p < end)
        *(*p)++ = tmp[--n];
}
static void fmt_i32(char **p, char *end, i32 v)
{
    if (v < 0 && *p < end)
    {
        *(*p)++ = '-';
        fmt_u32(p, end, (u32)(-(i64)v));
    }
    else
    {
        fmt_u32(p, end, (u32)v);
    }
}
static void fmt_str(char **p, char *end, const char *s)
{
    while (s && *s && *p < end)
        *(*p)++ = *s++;
}
static void asi_print_svc(const char *prefix, const char *name, i32 pid)
{
    char line[160];
    char *p = line;
    char *end = line + sizeof(line) - 1;
    fmt_str(&p, end, prefix);
    fmt_str(&p, end, name);
    fmt_str(&p, end, "' [PID ");
    fmt_i32(&p, end, pid);
    fmt_str(&p, end, "]\n");
    *p = '\0';
    asi_print(line);
}
static void trim_ws(char *s)
{
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (p != s)
    {
        usize len = strlen(p);
        for (usize i = 0; i <= len; i++)
            s[i] = p[i];
    }
    usize len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n'))
        s[--len] = '\0';
}
static bool has_rel_file(const char *rel)
{
    tin_handle h = TIN_HANDLE_INVALID;
    if (tin_fs_open(root_h__, rel, strlen(rel), TIN_OPEN_STAT_ONLY, TIN_RIGHT_STAT, 0, &h) != 0)
        return false;
    tin_handle_close(h);
    return true;
}
static int read_rel_file(const char *rel, char *buf, usize cap, usize *out_len)
{
    tin_handle h = TIN_HANDLE_INVALID;
    tin_status rc = tin_fs_open(root_h__, rel, strlen(rel), TIN_OPEN_READ, TIN_RIGHT_READ, 0, &h);
    if (rc != 0)
        return rc;
    usize total = 0;
    while (total + 1 < cap)
    {
        usize step = 0;
        rc = tin_io_read(h, buf + total, cap - 1 - total, &step);
        if (rc != 0 || step == 0)
            break;
        total += step;
    }
    buf[total] = '\0';
    tin_handle_close(h);
    if (out_len)
        *out_len = total;
    return 0;
}
static int write_rel_file(const char *rel, const char *data, usize len, u32 mode)
{
    tin_handle h = TIN_HANDLE_INVALID;
    tin_status rc = tin_fs_open(root_h__, rel, strlen(rel), TIN_OPEN_WRITE | TIN_OPEN_CREAT | TIN_OPEN_TRUNC, TIN_RIGHT_WRITE, mode, &h);
    if (rc != 0)
        return rc;
    usize sent = 0;
    while (sent < len)
    {
        usize step = 0;
        rc = tin_io_write(h, data + sent, len - sent, &step);
        if (rc != 0 || step == 0)
        {
            tin_handle_close(h);
            return rc ? rc : -err_io;
        }
        sent += step;
    }
    tin_handle_close(h);
    tin_fs_chmod(root_h__, rel, strlen(rel), mode);
    return 0;
}
static bool ini_buf_get(const char *ini_text, const char *section, const char *key, char *out_val, usize cap)
{
    if (!ini_text || !section || !key || !out_val || cap == 0)
        return false;
    char cur_sec[64];
    cur_sec[0] = '\0';
    const char *p = ini_text;
    while (*p)
    {
        char line[256];
        usize li = 0;
        while (*p && *p != '\n' && li + 1 < sizeof(line))
        {
            if (*p != '\r')
                line[li++] = *p;
            p++;
        }
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            p++;
        line[li] = '\0';
        trim_ws(line);
        if (line[0] == '\0' || line[0] == ';' || line[0] == '#')
            continue;
        if (line[0] == '[')
        {
            char *end = strchr(line + 1, ']');
            if (end)
            {
                *end = '\0';
                strncpy(cur_sec, line + 1, sizeof(cur_sec) - 1);
                trim_ws(cur_sec);
            }
            continue;
        }
        if (strcmp(cur_sec, section) != 0)
            continue;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char kbuf[64];
        strncpy(kbuf, line, sizeof(kbuf) - 1);
        kbuf[sizeof(kbuf) - 1] = '\0';
        trim_ws(kbuf);
        if (strcmp(kbuf, key) == 0)
        {
            char vbuf[256];
            strncpy(vbuf, eq + 1, sizeof(vbuf) - 1);
            vbuf[sizeof(vbuf) - 1] = '\0';
            trim_ws(vbuf);
            strncpy(out_val, vbuf, cap - 1);
            out_val[cap - 1] = '\0';
            return true;
        }
    }
    return false;
}
static int parse_int_val(const char *s, int def_val)
{
    if (!s || !s[0])
        return def_val;
    int sign = 1;
    usize i = 0;
    if (s[0] == '-')
    {
        sign = -1;
        i = 1;
    }
    int v = 0;
    bool any = false;
    while (s[i] >= '0' && s[i] <= '9')
    {
        any = true;
        v = v * 10 + (s[i] - '0');
        i++;
    }
    return any ? (sign * v) : def_val;
}
static void ini_set_rel(const char *rel, const char *section, const char *key, const char *val)
{
    char text[4096];
    usize tlen = 0;
    if (read_rel_file(rel, text, sizeof(text), &tlen) != 0)
        return;
    char out[4096];
    usize oi = 0;
    char cur_sec[64];
    cur_sec[0] = '\0';
    bool replaced = false;
    const char *p = text;
    while (*p && oi + 260 < sizeof(out))
    {
        const char *ls = p;
        while (*p && *p != '\n')
            p++;
        usize raw_len = (usize)(p - ls);
        if (*p == '\n')
            p++;
        char line[256];
        usize cp = raw_len < sizeof(line) - 1 ? raw_len : sizeof(line) - 1;
        memcpy(line, ls, cp);
        line[cp] = '\0';
        trim_ws(line);
        if (line[0] == '[')
        {
            char *end = strchr(line + 1, ']');
            if (end)
            {
                *end = '\0';
                strncpy(cur_sec, line + 1, sizeof(cur_sec) - 1);
                trim_ws(cur_sec);
            }
        }
        else if (strcmp(cur_sec, section) == 0 && line[0] != ';' && line[0] != '#')
        {
            char *eq = strchr(line, '=');
            if (eq)
            {
                *eq = '\0';
                trim_ws(line);
                if (strcmp(line, key) == 0)
                {
                    char *op = out + oi;
                    char *oend = out + sizeof(out) - 2;
                    fmt_str(&op, oend, key);
                    fmt_str(&op, oend, "=");
                    fmt_str(&op, oend, val);
                    fmt_str(&op, oend, "\n");
                    oi = (usize)(op - out);
                    replaced = true;
                    continue;
                }
            }
        }
        if (oi + raw_len + 2 < sizeof(out))
        {
            memcpy(out + oi, ls, raw_len);
            oi += raw_len;
            out[oi++] = '\n';
        }
    }
    if (replaced)
        write_rel_file(rel, out, oi, 0644U);
}
static i32 lookup_latest_pid(const char *cmd_name)
{
    tin_proc_info plist[64];
    usize cnt = 0;
    if (tin_proc_list(plist, 64, &cnt) != 0)
        return 1;
    i32 best = -1;
    for (usize i = 0; i < cnt; i++)
    {
        if (plist[i].ppid_ == 1 && strcmp(plist[i].name_, cmd_name) == 0)
        {
            if (plist[i].pid_ > best)
                best = plist[i].pid_;
        }
    }
    return best > 0 ? best : 1;
}
static tin_handle asi__spawn_cmd(const char *cmd_line, i32 *out_pid)
{
    if (out_pid)
        *out_pid = -1;
    if (!cmd_line || !cmd_line[0])
        return TIN_HANDLE_INVALID;
    char blob[512];
    usize bi = 0;
    u32 argc = 0;
    char exe_rel[128];
    const char *p = cmd_line;
    while (*p == ' ' || *p == '\t')
        p++;
    if (!*p)
        return TIN_HANDLE_INVALID;
    usize ei = 0;
    while (*p && *p != ' ' && *p != '\t')
    {
        if (ei + 1 < sizeof(exe_rel))
            exe_rel[ei++] = *p;
        if (bi + 2 < sizeof(blob))
            blob[bi++] = *p;
        p++;
    }
    exe_rel[ei] = '\0';
    if (bi + 1 >= sizeof(blob))
        return TIN_HANDLE_INVALID;
    blob[bi++] = '\0';
    argc = 1;
    while (*p)
    {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        while (*p && *p != ' ' && *p != '\t')
        {
            if (bi + 2 < sizeof(blob))
                blob[bi++] = *p;
            p++;
        }
        if (bi + 1 < sizeof(blob))
        {
            blob[bi++] = '\0';
            argc++;
        }
    }
    const char *open_rel = exe_rel[0] == '/' ? exe_rel + 1 : exe_rel;
    tin_handle exe_h = TIN_HANDLE_INVALID;
    if (tin_fs_open(root_h__, open_rel, strlen(open_rel), TIN_OPEN_READ, TIN_RIGHT_READ | TIN_RIGHT_EXEC | TIN_RIGHT_STAT, 0, &exe_h) != 0)
        return TIN_HANDLE_INVALID;
    tin_spawn_inherit inh[5];
    u32 inh_n = 0;
    for (u32 s = 0; s < 5; s++)
    {
        if (si__->slots_[s] != TIN_HANDLE_INVALID)
        {
            inh[inh_n].src_ = si__->slots_[s];
            inh[inh_n].dst_slot_ = s;
            inh[inh_n].rights_ = 0;
            inh_n++;
        }
    }
    tin_spawn_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.size_ = sizeof(opts);
    opts.profile_ = 0;
    opts.argc_ = argc;
    opts.argv_blob_ = blob;
    opts.argv_blob_len_ = bi;
    opts.inherit_ = inh;
    opts.inherit_count_ = inh_n;
    tin_handle proc_h = TIN_HANDLE_INVALID;
    tin_status rc = tin_proc_spawn(exe_h, &opts, &proc_h);
    tin_handle_close(exe_h);
    if (rc != 0)
        return TIN_HANDLE_INVALID;
    if (out_pid)
        *out_pid = lookup_latest_pid(exe_rel);
    return proc_h;
}
static struct service *grp_service(const char *name)
{
    for (int i = 0; i < num_services__; i++)
    {
        if (strcmp(services__[i].name_, name) == 0)
            return &services__[i];
    }
    return (struct service *)0;
}
static struct service *asi__get_or_add_service(const char *name)
{
    struct service *s = grp_service(name);
    if (s)
        return s;
    if (num_services__ >= MAX_SERVICES)
        return (struct service *)0;
    s = &services__[num_services__++];
    memset(s, 0, sizeof(*s));
    strncpy(s->name_, name, 31);
    s->pid_ = -1;
    strcpy(s->status_, "stopped");
    return s;
}
static void asi__write_status(void)
{
    char out[4096];
    char *p = out;
    char *end = out + sizeof(out) - 1;
    for (int i = 0; i < num_services__; i++)
    {
        struct service *s = &services__[i];
        fmt_str(&p, end, "NAME=");
        fmt_str(&p, end, s->name_);
        fmt_str(&p, end, "|STATUS=");
        fmt_str(&p, end, s->status_);
        fmt_str(&p, end, "|PID=");
        fmt_i32(&p, end, s->pid_);
        fmt_str(&p, end, "|RESTART=");
        fmt_u32(&p, end, s->should_restart_ ? 1U : 0U);
        fmt_str(&p, end, "|ENABLED=");
        fmt_u32(&p, end, s->is_enabled_ ? 1U : 0U);
        fmt_str(&p, end, "|TYPE=");
        fmt_str(&p, end, s->type_);
        fmt_str(&p, end, "|DESC=");
        fmt_str(&p, end, s->desc_);
        fmt_str(&p, end, "|CMD=");
        fmt_str(&p, end, s->cmd_);
        fmt_str(&p, end, "\n");
    }
    *p = '\0';
    write_rel_file(ASI_STATUS_REL, out, (usize)(p - out), 0644U);
}
static void asi__discover_services(const char *ini_text)
{
    const char *p = ini_text;
    while (*p)
    {
        char line[256];
        usize li = 0;
        while (*p && *p != '\n' && li + 1 < sizeof(line))
        {
            if (*p != '\r')
                line[li++] = *p;
            p++;
        }
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            p++;
        line[li] = '\0';
        trim_ws(line);
        if (line[0] == '[' && (strncmp(line, "[service:", 9) == 0 || strncmp(line, "[SERVICE:", 9) == 0))
        {
            char *ns = line + 9;
            char *end = strchr(ns, ']');
            if (end)
            {
                *end = '\0';
                asi__get_or_add_service(ns);
            }
        }
    }
}
static void sleep_ms(tin_handle timer_h, u64 ms)
{
    if (timer_h == TIN_HANDLE_INVALID)
        return;
    tin_timer_set(timer_h, ms * 1000000ULL, false);
    usize idx = 0;
    tin_wait(&timer_h, 1, TIN_WAIT_FOREVER, &idx);
}
static void asi__load_config(bool is_initial, tin_handle timer_h)
{
    char ini_text[4096];
    usize ilen = 0;
    if (read_rel_file(ASI_CONFIG_REL, ini_text, sizeof(ini_text), &ilen) != 0)
        return;
    char users_text[2048];
    users_text[0] = '\0';
    read_rel_file(USERS_INI_REL, users_text, sizeof(users_text), (usize *)0);
    char vbuf[256];
    if (ini_buf_get(ini_text, "system", "quiet_boot", vbuf, sizeof(vbuf)))
        is_quiet_boot__ = (parse_int_val(vbuf, 1) != 0);
    asi__get_or_add_service("startup");
    asi__get_or_add_service("console");
    asi__get_or_add_service("telnetd");
    asi__discover_services(ini_text);
    for (int i = 0; i < num_services__; i++)
    {
        struct service *s = &services__[i];
        char sec[64];
        char *sp = sec;
        fmt_str(&sp, sec + sizeof(sec) - 1, "service:");
        fmt_str(&sp, sec + sizeof(sec) - 1, s->name_);
        *sp = '\0';
        if (!ini_buf_get(ini_text, sec, "description", s->desc_, sizeof(s->desc_)))
            strncpy(s->desc_, s->name_, sizeof(s->desc_) - 1);
        if (!ini_buf_get(ini_text, sec, "command", s->cmd_, sizeof(s->cmd_)))
            s->cmd_[0] = '\0';
        if (!ini_buf_get(ini_text, sec, "type", s->type_, sizeof(s->type_)))
            strcpy(s->type_, "daemon");
        if (!ini_buf_get(ini_text, sec, "user", s->user_, sizeof(s->user_)))
            strcpy(s->user_, "root");
        s->should_restart_ = ini_buf_get(ini_text, sec, "restart", vbuf, sizeof(vbuf)) ? (parse_int_val(vbuf, 1) != 0) : true;
        s->is_enabled_ = ini_buf_get(ini_text, sec, "enabled", vbuf, sizeof(vbuf)) ? (parse_int_val(vbuf, 1) != 0) : true;
        if (s->is_enabled_ && s->user_[0] != '\0' && strcmp(s->user_, "root") != 0 && users_text[0])
        {
            if (ini_buf_get(users_text, s->user_, "nologin", vbuf, sizeof(vbuf)) && parse_int_val(vbuf, 0) != 0)
                s->is_enabled_ = false;
        }
        if (s->cmd_[0] == '\0')
        {
            if (strcmp(s->name_, "startup") == 0)
            {
                strcpy(s->cmd_, "/System/shell.elf /System/Configuration/startup.sh");
                strcpy(s->type_, "oneshot");
            }
            else if (strcmp(s->name_, "console") == 0)
            {
                strcpy(s->cmd_, "/System/shell.elf -u Common");
                strcpy(s->type_, "interactive");
            }
            else if (strcmp(s->name_, "telnetd") == 0)
            {
                strcpy(s->cmd_, "/System/Server/telnetd.elf");
                strcpy(s->type_, "daemon");
            }
        }
    }
    if (is_initial)
    {
        const char *phases[3] = {"oneshot", "daemon", "interactive"};
        for (int p = 0; p < 3; p++)
        {
            for (int i = 0; i < num_services__; i++)
            {
                struct service *s = &services__[i];
                if (strcmp(s->type_, phases[p]) != 0)
                    continue;
                if (!s->is_enabled_)
                {
                    s->proc_h_ = TIN_HANDLE_INVALID;
                    s->pid_ = -1;
                    strcpy(s->status_, "disabled");
                }
                else if (p == 0)
                {
                    if (has_rel_file("System/Configuration/startup.sh") || has_rel_file("System/Configuration/startup.bat"))
                    {
                        tin_handle oh = asi__spawn_cmd(s->cmd_, (i32 *)0);
                        if (oh != TIN_HANDLE_INVALID)
                        {
                            usize idx = 0;
                            tin_wait(&oh, 1, TIN_WAIT_FOREVER, &idx);
                            tin_handle_close(oh);
                        }
                    }
                    s->proc_h_ = TIN_HANDLE_INVALID;
                    s->pid_ = -1;
                    strcpy(s->status_, "stopped");
                }
                else
                {
                    s->proc_h_ = asi__spawn_cmd(s->cmd_, &s->pid_);
                    if (s->proc_h_ != TIN_HANDLE_INVALID)
                    {
                        strcpy(s->status_, "running");
                        if (p == 1 && !is_quiet_boot__)
                            asi_print_svc("asi: spawned daemon '", s->name_, s->pid_);
                    }
                    else
                    {
                        s->pid_ = -1;
                        strcpy(s->status_, "failed");
                    }
                }
                asi__write_status();
            }
        }
    }
    else
    {
        for (int i = 0; i < num_services__; i++)
        {
            struct service *s = &services__[i];
            if (s->is_enabled_)
            {
                if (s->proc_h_ == TIN_HANDLE_INVALID && strcmp(s->type_, "oneshot") != 0)
                {
                    s->proc_h_ = asi__spawn_cmd(s->cmd_, &s->pid_);
                    if (s->proc_h_ != TIN_HANDLE_INVALID)
                    {
                        strcpy(s->status_, "running");
                        asi_print_svc("asi: started service '", s->name_, s->pid_);
                    }
                    else
                    {
                        s->pid_ = -1;
                        strcpy(s->status_, "failed");
                    }
                }
            }
            else if (s->proc_h_ != TIN_HANDLE_INVALID)
            {
                asi_print_svc("asi: stopping service '", s->name_, s->pid_);
                tin_proc_kill(s->proc_h_);
                tin_handle_close(s->proc_h_);
                s->proc_h_ = TIN_HANDLE_INVALID;
                s->pid_ = -1;
                strcpy(s->status_, "disabled");
            }
        }
    }
    (void)timer_h;
    asi__write_status();
}
static void asi__handle_ctrl_file(tin_handle timer_h)
{
    char cmd[256];
    usize clen = 0;
    if (read_rel_file(ASI_CMD_REL, cmd, sizeof(cmd), &clen) != 0)
        return;
    tin_fs_unlink(root_h__, ASI_CMD_REL, strlen(ASI_CMD_REL));
    trim_ws(cmd);
    if (cmd[0] == '\0')
        return;
    if (strcmp(cmd, "RELOAD") == 0)
    {
        asi_print("asi: control command -> RELOAD\n");
        asi__load_config(false, timer_h);
        return;
    }
    if (strncmp(cmd, "START ", 6) == 0 || strncmp(cmd, "STOP ", 5) == 0 || strncmp(cmd, "RESTART ", 8) == 0)
    {
        bool is_start = (strncmp(cmd, "START ", 6) == 0);
        bool is_stop = (strncmp(cmd, "STOP ", 5) == 0);
        char *target = cmd + (is_start ? 6 : (is_stop ? 5 : 8));
        trim_ws(target);
        struct service *s = grp_service(target);
        if (!s)
            return;
        char sec[64];
        char *sp = sec;
        fmt_str(&sp, sec + sizeof(sec) - 1, "service:");
        fmt_str(&sp, sec + sizeof(sec) - 1, s->name_);
        *sp = '\0';
        if (is_start)
        {
            s->is_enabled_ = true;
            ini_set_rel(ASI_CONFIG_REL, sec, "enabled", "1");
            if (s->proc_h_ == TIN_HANDLE_INVALID)
            {
                s->proc_h_ = asi__spawn_cmd(s->cmd_, &s->pid_);
                strcpy(s->status_, s->proc_h_ != TIN_HANDLE_INVALID ? "running" : "failed");
                if (s->proc_h_ != TIN_HANDLE_INVALID)
                    asi_print_svc("asi: started service '", s->name_, s->pid_);
            }
        }
        else if (is_stop)
        {
            s->is_enabled_ = false;
            ini_set_rel(ASI_CONFIG_REL, sec, "enabled", "0");
            if (s->proc_h_ != TIN_HANDLE_INVALID)
            {
                asi_print_svc("asi: stopping service '", s->name_, s->pid_);
                tin_proc_kill(s->proc_h_);
                tin_handle_close(s->proc_h_);
                s->proc_h_ = TIN_HANDLE_INVALID;
                s->pid_ = -1;
            }
            strcpy(s->status_, "stopped");
        }
        else
        {
            s->is_enabled_ = true;
            if (s->proc_h_ != TIN_HANDLE_INVALID)
            {
                asi_print_svc("asi: terminating old instance '", s->name_, s->pid_);
                tin_proc_kill(s->proc_h_);
                tin_handle_close(s->proc_h_);
                s->proc_h_ = TIN_HANDLE_INVALID;
                s->pid_ = -1;
            }
            sleep_ms(timer_h, 100);
            s->proc_h_ = asi__spawn_cmd(s->cmd_, &s->pid_);
            strcpy(s->status_, s->proc_h_ != TIN_HANDLE_INVALID ? "running" : "failed");
            if (s->proc_h_ != TIN_HANDLE_INVALID)
                asi_print_svc("asi: restarted service '", s->name_, s->pid_);
        }
        asi__write_status();
    }
}
int main(int argc, char **argv, char **envp)
{
    (void)argc;
    (void)argv;
    (void)envp;
    si__ = tin_startinfo_get();
    root_h__ = si__ ? si__->slots_[4] : TIN_HANDLE_INVALID;
    tin_handle timer_h = TIN_HANDLE_INVALID;
    tin_timer_create(0, &timer_h);
    asi__load_config(true, timer_h);
    if (!is_quiet_boot__)
        asi_print("asi: ASI (A System Initializer) [Tin32b PID 1] active\n");
    for (;;)
    {
        if (has_rel_file(ASI_CMD_REL))
            asi__handle_ctrl_file(timer_h);
        for (int i = 0; i < num_services__; i++)
        {
            struct service *s = &services__[i];
            if (s->proc_h_ == TIN_HANDLE_INVALID)
                continue;
            i32 code = 0;
            if (tin_proc_exit_code(s->proc_h_, &code) == 0)
            {
                tin_handle_close(s->proc_h_);
                s->proc_h_ = TIN_HANDLE_INVALID;
                s->pid_ = -1;
                if (s->is_enabled_ && s->should_restart_)
                {
                    s->restart_cnt_++;
                    sleep_ms(timer_h, 200);
                    s->proc_h_ = asi__spawn_cmd(s->cmd_, &s->pid_);
                    strcpy(s->status_, s->proc_h_ != TIN_HANDLE_INVALID ? "running" : "failed");
                    if (!is_quiet_boot__ && s->proc_h_ != TIN_HANDLE_INVALID)
                        asi_print_svc("asi: respawned service '", s->name_, s->pid_);
                }
                else
                {
                    strcpy(s->status_, "stopped");
                }
                asi__write_status();
            }
        }
        struct service *con = grp_service("console");
        if (con && con->is_enabled_ && con->proc_h_ == TIN_HANDLE_INVALID)
        {
            sleep_ms(timer_h, 500);
            con->proc_h_ = asi__spawn_cmd(con->cmd_, &con->pid_);
            if (con->proc_h_ == TIN_HANDLE_INVALID)
            {
                asi_print("asi: fatal: console failed, fallback root shell\n");
                con->proc_h_ = asi__spawn_cmd("/System/shell.elf", &con->pid_);
            }
            strcpy(con->status_, con->proc_h_ != TIN_HANDLE_INVALID ? "running" : "failed");
            asi__write_status();
        }
        sleep_ms(timer_h, 50);
    }
    return 0;
}

// end