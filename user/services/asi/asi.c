// asi.c
// last updated: 21/11/2026
#include <triesta/fs.h>
#include <triesta/handle.h>
#include <triesta/io.h>
#include <triesta/path.h>
#include <triesta/proc.h>
#include <triesta/sys.h>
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
#define ASI_REPLY_REL "System/Configuration/asi.reply"
#define CRASH_WINDOW_NS (15000000000ULL)
#define CRASH_MAX_RAPID 5U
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
    u32 rapid_crashes_;
    u64 window_start_ns_;
    u64 next_restart_ns_;
    bool pending_restart_;
    char status_[16];
};
struct asi_cfg_entry
{
    char name_[32];
    char desc_[64];
    char cmd_[256];
    char type_[16];
    char user_[32];
    bool is_enabled_;
    bool should_restart_;
    bool has_type_;
    bool has_enabled_;
};
struct asi_cfg_plan
{
    bool quiet_boot_;
    int count_;
    struct asi_cfg_entry svcs_[MAX_SERVICES];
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
static void strip_comment(char *s)
{
    bool prev_ws = true;
    for (usize i = 0; s[i]; i++)
    {
        if (prev_ws && (s[i] == ';' || s[i] == '#'))
        {
            s[i] = '\0';
            return;
        }
        prev_ws = (s[i] == ' ' || s[i] == '\t');
    }
}
static bool is_case_eq(const char *a, const char *b)
{
    if (!a || !b)
        return false;
    while (*a && *b)
    {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z')
            ca += 32;
        if (cb >= 'A' && cb <= 'Z')
            cb += 32;
        if (ca != cb)
            return false;
    }
    return *a == '\0' && *b == '\0';
}
static bool parse_strict_bool(const char *s, bool *out_b)
{
    if (!s || !out_b)
        return false;
    if (is_case_eq(s, "1") || is_case_eq(s, "true") || is_case_eq(s, "yes") || is_case_eq(s, "on"))
    {
        *out_b = true;
        return true;
    }
    if (is_case_eq(s, "0") || is_case_eq(s, "false") || is_case_eq(s, "no") || is_case_eq(s, "off"))
    {
        *out_b = false;
        return true;
    }
    return false;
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
        strip_comment(line);
        trim_ws(line);
        if (line[0] == '\0')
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
static bool has_users_section(const char *users_text, const char *user)
{
    char sec[64];
    if (!user || !user[0])
        return false;
    if (strcmp(user, "root") == 0)
        return true;
    const char *p = users_text;
    while (p && *p)
    {
        char line[128];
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
        if (line[0] == '[')
        {
            char *end = strchr(line + 1, ']');
            if (end)
            {
                *end = '\0';
                strncpy(sec, line + 1, sizeof(sec) - 1);
                sec[sizeof(sec) - 1] = '\0';
                trim_ws(sec);
                if (strcmp(sec, user) == 0)
                    return true;
            }
        }
    }
    return false;
}
static void set_asi_err(char *err_buf, usize cap, int line, const char *a, const char *b)
{
    if (!err_buf || cap == 0)
        return;
    char *p = err_buf;
    char *end = err_buf + cap - 1;
    fmt_str(&p, end, "ERR asi.ini");
    if (line > 0)
    {
        fmt_str(&p, end, ":");
        fmt_i32(&p, end, line);
    }
    fmt_str(&p, end, ": error: ");
    fmt_str(&p, end, a);
    if (b)
        fmt_str(&p, end, b);
    fmt_str(&p, end, "\n");
    *p = '\0';
}
static bool asi__validate_ini(const char *ini_text, const char *users_text, struct asi_cfg_plan *out_plan, char *err_buf, usize err_cap)
{
    memset(out_plan, 0, sizeof(*out_plan));
    out_plan->quiet_boot_ = true;
    int cur_mode = 0;
    struct asi_cfg_entry *cur_svc = (struct asi_cfg_entry *)0;
    int line_no = 0;
    const char *p = ini_text;
    while (*p)
    {
        line_no++;
        char line[320];
        usize li = 0;
        bool overflow = false;
        while (*p && *p != '\n')
        {
            if (*p != '\r')
            {
                if (li + 1 < sizeof(line))
                    line[li++] = *p;
                else
                    overflow = true;
            }
            p++;
        }
        if (*p == '\n')
            p++;
        line[li] = '\0';
        strip_comment(line);
        trim_ws(line);
        if (!line[0])
            continue;
        if (overflow)
        {
            set_asi_err(err_buf, err_cap, line_no, "line exceeds maximum length", (const char *)0);
            return false;
        }
        if (line[0] == '[')
        {
            char *rbr = strchr(line + 1, ']');
            if (!rbr)
            {
                set_asi_err(err_buf, err_cap, line_no, "unclosed section header", (const char *)0);
                return false;
            }
            char *trail = rbr + 1;
            trim_ws(trail);
            if (trail[0] != '\0')
            {
                set_asi_err(err_buf, err_cap, line_no, "unexpected text after ']'", (const char *)0);
                return false;
            }
            *rbr = '\0';
            char *sname = line + 1;
            trim_ws(sname);
            if (is_case_eq(sname, "system"))
            {
                cur_mode = 1;
                cur_svc = (struct asi_cfg_entry *)0;
                continue;
            }
            if (strncmp(sname, "service:", 8) == 0 || strncmp(sname, "SERVICE:", 8) == 0)
            {
                char *svc_name = sname + 8;
                trim_ws(svc_name);
                if (!svc_name[0] || strlen(svc_name) >= 32)
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid service name in section header", (const char *)0);
                    return false;
                }
                for (int i = 0; i < out_plan->count_; i++)
                {
                    if (strcmp(out_plan->svcs_[i].name_, svc_name) == 0)
                    {
                        set_asi_err(err_buf, err_cap, line_no, "duplicate service section: ", svc_name);
                        return false;
                    }
                }
                if (out_plan->count_ >= MAX_SERVICES)
                {
                    set_asi_err(err_buf, err_cap, line_no, "exceeded max services limit", (const char *)0);
                    return false;
                }
                cur_mode = 2;
                cur_svc = &out_plan->svcs_[out_plan->count_++];
                memset(cur_svc, 0, sizeof(*cur_svc));
                strncpy(cur_svc->name_, svc_name, 31);
                strcpy(cur_svc->desc_, svc_name);
                strcpy(cur_svc->type_, "daemon");
                strcpy(cur_svc->user_, "root");
                cur_svc->is_enabled_ = true;
                cur_svc->should_restart_ = true;
                continue;
            }
            set_asi_err(err_buf, err_cap, line_no, "unknown section: ", sname);
            return false;
        }
        if (cur_mode == 0)
        {
            set_asi_err(err_buf, err_cap, line_no, "key-value pair outside any [section]", (const char *)0);
            return false;
        }
        char *eq = strchr(line, '=');
        if (!eq)
        {
            set_asi_err(err_buf, err_cap, line_no, "syntax error: missing '=' in ", line);
            return false;
        }
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        trim_ws(key);
        trim_ws(val);
        if (!key[0])
        {
            set_asi_err(err_buf, err_cap, line_no, "empty key name before '='", (const char *)0);
            return false;
        }
        if (cur_mode == 1)
        {
            if (is_case_eq(key, "quiet_boot"))
            {
                if (!parse_strict_bool(val, &out_plan->quiet_boot_))
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid boolean for quiet_boot: ", val);
                    return false;
                }
            }
            else if (!is_case_eq(key, "hostname") && !is_case_eq(key, "default_user"))
            {
                set_asi_err(err_buf, err_cap, line_no, "unknown [system] key: ", key);
                return false;
            }
            continue;
        }
        if (cur_mode == 2 && cur_svc)
        {
            if (is_case_eq(key, "description"))
            {
                strncpy(cur_svc->desc_, val, 63);
            }
            else if (is_case_eq(key, "command"))
            {
                if (!val[0])
                {
                    set_asi_err(err_buf, err_cap, line_no, "empty command value", (const char *)0);
                    return false;
                }
                strncpy(cur_svc->cmd_, val, 255);
            }
            else if (is_case_eq(key, "type"))
            {
                if (!is_case_eq(val, "oneshot") && !is_case_eq(val, "daemon") && !is_case_eq(val, "interactive"))
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid service type (expected oneshot|daemon|interactive): ", val);
                    return false;
                }
                strncpy(cur_svc->type_, val, 15);
                cur_svc->has_type_ = true;
            }
            else if (is_case_eq(key, "user"))
            {
                if (!val[0])
                {
                    set_asi_err(err_buf, err_cap, line_no, "empty user value", (const char *)0);
                    return false;
                }
                if (users_text[0] && !has_users_section(users_text, val))
                {
                    set_asi_err(err_buf, err_cap, line_no, "unknown service user not in users.ini: ", val);
                    return false;
                }
                strncpy(cur_svc->user_, val, 31);
            }
            else if (is_case_eq(key, "restart"))
            {
                if (!parse_strict_bool(val, &cur_svc->should_restart_))
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid boolean for restart: ", val);
                    return false;
                }
            }
            else if (is_case_eq(key, "enabled"))
            {
                if (!parse_strict_bool(val, &cur_svc->is_enabled_))
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid boolean for enabled: ", val);
                    return false;
                }
                cur_svc->has_enabled_ = true;
            }
            else
            {
                set_asi_err(err_buf, err_cap, line_no, "unknown service key: ", key);
                return false;
            }
        }
    }
    for (int i = 0; i < out_plan->count_; i++)
    {
        struct asi_cfg_entry *e = &out_plan->svcs_[i];
        if (!e->cmd_[0])
        {
            set_asi_err(err_buf, err_cap, 0, "service missing command=: ", e->name_);
            return false;
        }
        char exe_rel[128];
        const char *cp = e->cmd_;
        while (*cp == ' ' || *cp == '\t')
            cp++;
        usize ei = 0;
        while (*cp && *cp != ' ' && *cp != '\t' && ei + 1 < sizeof(exe_rel))
            exe_rel[ei++] = *cp++;
        exe_rel[ei] = '\0';
        const char *rel = exe_rel[0] == '/' ? exe_rel + 1 : exe_rel;
        if (e->is_enabled_ && (!exe_rel[0] || !has_rel_file(rel)))
        {
            set_asi_err(err_buf, err_cap, 0, "enabled service command not found: ", exe_rel);
            return false;
        }
    }
    return true;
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
    {
        tin_handle_desc desc;
        memset(&desc, 0, sizeof(desc));
        desc.size_ = sizeof(desc);
        if (tin_handle_info(proc_h, &desc) == 0 && desc.obj_id_ > 0)
            *out_pid = desc.obj_id_;
        else
            *out_pid = 1;
    }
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
static void seed_fallback_plan(struct asi_cfg_plan *plan)
{
    memset(plan, 0, sizeof(*plan));
    plan->quiet_boot_ = true;
    plan->count_ = 3;
    strcpy(plan->svcs_[0].name_, "startup");
    strcpy(plan->svcs_[0].desc_, "System Startup Script");
    strcpy(plan->svcs_[0].cmd_, "/System/shell.elf /System/Configuration/startup.sh");
    strcpy(plan->svcs_[0].type_, "oneshot");
    strcpy(plan->svcs_[0].user_, "root");
    plan->svcs_[0].is_enabled_ = true;
    strcpy(plan->svcs_[1].name_, "console");
    strcpy(plan->svcs_[1].desc_, "Interactive User Console Session");
    strcpy(plan->svcs_[1].cmd_, "/System/shell.elf -u Common");
    strcpy(plan->svcs_[1].type_, "interactive");
    strcpy(plan->svcs_[1].user_, "Common");
    plan->svcs_[1].is_enabled_ = true;
    plan->svcs_[1].should_restart_ = true;
    strcpy(plan->svcs_[2].name_, "telnetd");
    strcpy(plan->svcs_[2].desc_, "Remote Telnet Terminal Daemon");
    strcpy(plan->svcs_[2].cmd_, "/System/Server/telnetd.elf");
    strcpy(plan->svcs_[2].type_, "daemon");
    strcpy(plan->svcs_[2].user_, "root");
    plan->svcs_[2].is_enabled_ = false;
    plan->svcs_[2].should_restart_ = true;
}
static bool asi__read_and_validate(struct asi_cfg_plan *out_plan, char *err_buf, usize err_cap)
{
    char ini_text[4096];
    usize ilen = 0;
    if (read_rel_file(ASI_CONFIG_REL, ini_text, sizeof(ini_text), &ilen) != 0)
    {
        set_asi_err(err_buf, err_cap, 0, "cannot read /System/Configuration/asi.ini", (const char *)0);
        return false;
    }
    char users_text[2048];
    users_text[0] = '\0';
    read_rel_file(USERS_INI_REL, users_text, sizeof(users_text), (usize *)0);
    if (!asi__validate_ini(ini_text, users_text, out_plan, err_buf, err_cap))
        return false;
    char vbuf[64];
    for (int i = 0; i < out_plan->count_; i++)
    {
        struct asi_cfg_entry *e = &out_plan->svcs_[i];
        if (e->is_enabled_ && strcmp(e->user_, "root") != 0 && users_text[0])
        {
            if (ini_buf_get(users_text, e->user_, "nologin", vbuf, sizeof(vbuf)))
            {
                bool nolog = false;
                if (parse_strict_bool(vbuf, &nolog) && nolog)
                    e->is_enabled_ = false;
            }
        }
    }
    return true;
}
static bool asi__load_config(bool is_initial, char *out_err, usize err_cap)
{
    struct asi_cfg_plan plan;
    if (!asi__read_and_validate(&plan, out_err, err_cap))
    {
        if (!is_initial)
            return false;
        asi_print(out_err);
        asi_print("asi: falling back to safe emergency defaults\n");
        seed_fallback_plan(&plan);
    }
    is_quiet_boot__ = plan.quiet_boot_;
    for (int i = 0; i < plan.count_; i++)
    {
        struct asi_cfg_entry *e = &plan.svcs_[i];
        struct service *s = asi__get_or_add_service(e->name_);
        if (!s)
            continue;
        strcpy(s->desc_, e->desc_);
        strcpy(s->cmd_, e->cmd_);
        strcpy(s->type_, e->type_);
        strcpy(s->user_, e->user_);
        s->should_restart_ = e->should_restart_;
        s->is_enabled_ = e->is_enabled_;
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
                s->pending_restart_ = false;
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
                s->pending_restart_ = false;
                strcpy(s->status_, "disabled");
            }
        }
        asi__write_status();
    }
    asi__write_status();
    return true;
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
    if (strcmp(cmd, "CHECK") == 0)
    {
        struct asi_cfg_plan plan;
        char err[256];
        if (asi__read_and_validate(&plan, err, sizeof(err)))
            write_rel_file(ASI_REPLY_REL, "OK\n", 3, 0644U);
        else
            write_rel_file(ASI_REPLY_REL, err, strlen(err), 0644U);
        return;
    }
    if (strcmp(cmd, "RELOAD") == 0)
    {
        char err[256];
        err[0] = '\0';
        asi_print("asi: control command -> RELOAD\n");
        if (asi__load_config(false, err, sizeof(err)))
            write_rel_file(ASI_REPLY_REL, "OK\n", 3, 0644U);
        else
        {
            asi_print(err);
            write_rel_file(ASI_REPLY_REL, err, strlen(err), 0644U);
        }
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
        s->rapid_crashes_ = 0;
        s->window_start_ns_ = 0;
        s->pending_restart_ = false;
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
            tin_timer_set(timer_h, 100ULL * 1000000ULL, false);
            usize tidx = 0;
            tin_wait(&timer_h, 1, TIN_WAIT_FOREVER, &tidx);
            s->proc_h_ = asi__spawn_cmd(s->cmd_, &s->pid_);
            strcpy(s->status_, s->proc_h_ != TIN_HANDLE_INVALID ? "running" : "failed");
            if (s->proc_h_ != TIN_HANDLE_INVALID)
                asi_print_svc("asi: restarted service '", s->name_, s->pid_);
        }
        asi__write_status();
    }
}
static void handle_exited_service(struct service *s, u64 now_ns)
{
    tin_handle_close(s->proc_h_);
    s->proc_h_ = TIN_HANDLE_INVALID;
    s->pid_ = -1;
    if (s->is_enabled_ && s->should_restart_)
    {
        if (s->window_start_ns_ == 0 || (now_ns - s->window_start_ns_) > CRASH_WINDOW_NS)
        {
            s->window_start_ns_ = now_ns;
            s->rapid_crashes_ = 1U;
        }
        else
        {
            s->rapid_crashes_++;
        }
        if (s->rapid_crashes_ > CRASH_MAX_RAPID && strcmp(s->name_, "console") != 0)
        {
            s->pending_restart_ = false;
            strcpy(s->status_, "failed");
            asi_print("asi: service crash-loop limit reached, pausing respawn\n");
        }
        else
        {
            u32 shift = (s->rapid_crashes_ > 1U) ? (s->rapid_crashes_ - 1U) : 0U;
            if (shift > 4U)
                shift = 4U;
            u64 delay_ns = (200ULL * 1000000ULL) << shift;
            s->next_restart_ns_ = now_ns + delay_ns;
            s->pending_restart_ = true;
            strcpy(s->status_, "restarting");
        }
    }
    else
    {
        strcpy(s->status_, "stopped");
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
    char boot_err[256];
    boot_err[0] = '\0';
    asi__load_config(true, boot_err, sizeof(boot_err));
    if (!is_quiet_boot__)
        asi_print("asi: ASI (A System Initializer) [Tin32b PID 1] active\n");
    for (;;)
    {
        if (has_rel_file(ASI_CMD_REL))
            asi__handle_ctrl_file(timer_h);
        u64 now_ns = tin_sys_mono_ns();
        bool status_dirty = false;
        for (int i = 0; i < num_services__; i++)
        {
            struct service *s = &services__[i];
            if (s->proc_h_ != TIN_HANDLE_INVALID)
            {
                i32 code = 0;
                if (tin_proc_exit_code(s->proc_h_, &code) == 0)
                {
                    handle_exited_service(s, now_ns);
                    status_dirty = true;
                }
            }
            if (s->pending_restart_ && s->is_enabled_ && s->proc_h_ == TIN_HANDLE_INVALID && now_ns >= s->next_restart_ns_)
            {
                s->pending_restart_ = false;
                s->restart_cnt_++;
                s->proc_h_ = asi__spawn_cmd(s->cmd_, &s->pid_);
                if (s->proc_h_ == TIN_HANDLE_INVALID && strcmp(s->name_, "console") == 0)
                {
                    asi_print("asi: fatal: console failed, fallback root shell\n");
                    s->proc_h_ = asi__spawn_cmd("/System/shell.elf", &s->pid_);
                }
                strcpy(s->status_, s->proc_h_ != TIN_HANDLE_INVALID ? "running" : "failed");
                if (!is_quiet_boot__ && s->proc_h_ != TIN_HANDLE_INVALID)
                    asi_print_svc("asi: respawned service '", s->name_, s->pid_);
                status_dirty = true;
            }
        }
        if (status_dirty)
            asi__write_status();
        tin_handle wait_hs[MAX_SERVICES + 1];
        usize wait_cnt = 0;
        for (int i = 0; i < num_services__; i++)
        {
            if (services__[i].proc_h_ != TIN_HANDLE_INVALID)
                wait_hs[wait_cnt++] = services__[i].proc_h_;
        }
        u64 wait_ns = TIN_WAIT_FOREVER;
        for (int i = 0; i < num_services__; i++)
        {
            if (services__[i].pending_restart_ && services__[i].is_enabled_)
            {
                u64 rem = (services__[i].next_restart_ns_ > now_ns) ? (services__[i].next_restart_ns_ - now_ns) : 1000000ULL;
                if (wait_ns == TIN_WAIT_FOREVER || rem < wait_ns)
                    wait_ns = rem;
            }
        }
        if (wait_cnt == 0)
        {
            u64 armed = (wait_ns == TIN_WAIT_FOREVER) ? 60000000000ULL : wait_ns;
            tin_timer_set(timer_h, armed, false);
            wait_hs[0] = timer_h;
            wait_cnt = 1;
            wait_ns = TIN_WAIT_FOREVER;
        }
        usize ready_idx = 0;
        tin_wait(wait_hs, wait_cnt, wait_ns, &ready_idx);
    }
    return 0;
}

// end
