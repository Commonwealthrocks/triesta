// asi_ini.c
// last updated: 26/12/2026
#include "asi.h"
static void set_asi_err(char *err_buf, usize cap, int line, const char *a, const char *b)
{
    if (!err_buf || cap == 0)
        return;
    char *p = err_buf;
    char *end = err_buf + cap - 1;
    asi__fmt_str(&p, end, "ERR asi.ini");
    if (line > 0)
    {
        asi__fmt_str(&p, end, ":");
        asi__fmt_i32(&p, end, line);
    }
    asi__fmt_str(&p, end, ": error: ");
    asi__fmt_str(&p, end, a);
    if (b)
        asi__fmt_str(&p, end, b);
    asi__fmt_str(&p, end, "\n");
    *p = '\0';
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
        asi__strip_comment(line);
        asi__trim_ws(line);
        if (line[0] == '\0')
            continue;
        if (line[0] == '[')
        {
            char *end = strchr(line + 1, ']');
            if (end)
            {
                *end = '\0';
                strncpy(cur_sec, line + 1, sizeof(cur_sec) - 1);
                cur_sec[sizeof(cur_sec) - 1] = '\0';
                asi__trim_ws(cur_sec);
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
        asi__trim_ws(kbuf);
        if (strcmp(kbuf, key) == 0)
        {
            char vbuf[256];
            strncpy(vbuf, eq + 1, sizeof(vbuf) - 1);
            vbuf[sizeof(vbuf) - 1] = '\0';
            asi__trim_ws(vbuf);
            strncpy(out_val, vbuf, cap - 1);
            out_val[cap - 1] = '\0';
            return true;
        }
    }
    return false;
}
static bool has_users_section(const char *users_text, const char *user)
{
    if (!user || !user[0])
        return false;
    if (strcmp(user, "root") == 0)
        return true;
    char sec[64];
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
        asi__trim_ws(line);
        if (line[0] == '[')
        {
            char *end = strchr(line + 1, ']');
            if (end)
            {
                *end = '\0';
                strncpy(sec, line + 1, sizeof(sec) - 1);
                sec[sizeof(sec) - 1] = '\0';
                asi__trim_ws(sec);
                if (strcmp(sec, user) == 0)
                    return true;
            }
        }
    }
    return false;
}
bool asi__lookup_user_cred(const char *users_text, const char *user, u32 *out_uid, u32 *out_gid, char *out_dir, usize dir_cap)
{
    if (out_dir && dir_cap > 0)
    {
        strncpy(out_dir, "/", dir_cap - 1);
        out_dir[dir_cap - 1] = '\0';
    }
    if (!user || !user[0])
        return false;
    if (strcmp(user, "root") == 0)
    {
        if (out_uid)
            *out_uid = 0;
        if (out_gid)
            *out_gid = 0;
        return true;
    }
    u32 uid = 0;
    u32 gid = 0;
    char vbuf[128];
    if (users_text && users_text[0])
    {
        if (!has_users_section(users_text, user))
            return false;
        if (!ini_buf_get(users_text, user, "uid", vbuf, sizeof(vbuf)) || !asi__parse_u32(vbuf, &uid))
            return false;
        if (ini_buf_get(users_text, user, "gid", vbuf, sizeof(vbuf)))
        {
            if (!asi__parse_u32(vbuf, &gid))
                return false;
        }
        else
        {
            gid = uid;
        }
        if (out_dir && dir_cap > 0)
        {
            if (ini_buf_get(users_text, user, "dir", vbuf, sizeof(vbuf)) && vbuf[0])
            {
                strncpy(out_dir, vbuf, dir_cap - 1);
                out_dir[dir_cap - 1] = '\0';
            }
            else if (uid != 0)
            {
                char *p = out_dir;
                char *end = out_dir + dir_cap - 1;
                asi__fmt_str(&p, end, "/Users/");
                asi__fmt_str(&p, end, user);
                *p = '\0';
            }
        }
    }
    else if (strcmp(user, "Common") == 0)
    {
        uid = 1000U;
        gid = 1000U;
        if (out_dir && dir_cap > 0)
        {
            strncpy(out_dir, "/Users/Common", dir_cap - 1);
            out_dir[dir_cap - 1] = '\0';
        }
    }
    else
    {
        return false;
    }
    if (out_uid)
        *out_uid = uid;
    if (out_gid)
        *out_gid = gid;
    return true;
}
static bool sort_plan_deps(struct asi_cfg_plan *plan, char *err_buf, usize err_cap)
{
    int n = plan->count_;
    if (n <= 1)
        return true;
    int dep_idx[ASI_MAX_SERVICES];
    for (int i = 0; i < n; i++)
    {
        dep_idx[i] = -1;
        if (!plan->svcs_[i].after_[0])
            continue;
        if (strcmp(plan->svcs_[i].after_, plan->svcs_[i].name_) == 0)
        {
            set_asi_err(err_buf, err_cap, 0, "service depends on itself: ", plan->svcs_[i].name_);
            return false;
        }
        for (int j = 0; j < n; j++)
        {
            if (strcmp(plan->svcs_[j].name_, plan->svcs_[i].after_) == 0)
            {
                dep_idx[i] = j;
                break;
            }
        }
        if (dep_idx[i] < 0)
        {
            set_asi_err(err_buf, err_cap, 0, "unknown after= dependency: ", plan->svcs_[i].after_);
            return false;
        }
    }
    bool placed[ASI_MAX_SERVICES];
    int order[ASI_MAX_SERVICES];
    memset(placed, 0, sizeof(placed));
    int done = 0;
    while (done < n)
    {
        bool progress = false;
        for (int i = 0; i < n; i++)
        {
            if (placed[i])
                continue;
            if (dep_idx[i] < 0 || placed[dep_idx[i]])
            {
                placed[i] = true;
                order[done++] = i;
                progress = true;
            }
        }
        if (!progress)
        {
            set_asi_err(err_buf, err_cap, 0, "cyclic after= service dependency", (const char *)0);
            return false;
        }
    }
    struct asi_cfg_entry *tmp = (struct asi_cfg_entry *)malloc(sizeof(plan->svcs_));
    if (!tmp)
        return true;
    for (int i = 0; i < n; i++)
        tmp[i] = plan->svcs_[order[i]];
    memcpy(plan->svcs_, tmp, (usize)n * sizeof(struct asi_cfg_entry));
    free(tmp);
    return true;
}
static bool validate_ini(const char *ini_text, const char *users_text, struct asi_cfg_plan *out_plan, char *err_buf, usize err_cap)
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
        char line[1280];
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
        asi__strip_comment(line);
        asi__trim_ws(line);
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
            asi__trim_ws(trail);
            if (trail[0] != '\0')
            {
                set_asi_err(err_buf, err_cap, line_no, "unexpected text after ']'", (const char *)0);
                return false;
            }
            *rbr = '\0';
            char *sname = line + 1;
            asi__trim_ws(sname);
            if (asi__is_case_eq(sname, "system"))
            {
                cur_mode = 1;
                cur_svc = (struct asi_cfg_entry *)0;
                continue;
            }
            if (strncmp(sname, "service:", 8) == 0 || strncmp(sname, "SERVICE:", 8) == 0)
            {
                char *svc_name = sname + 8;
                asi__trim_ws(svc_name);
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
                if (out_plan->count_ >= ASI_MAX_SERVICES)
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
                cur_svc->stop_timeout_ms_ = ASI_DEFAULT_STOP_MS;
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
        asi__trim_ws(key);
        asi__trim_ws(val);
        if (!key[0])
        {
            set_asi_err(err_buf, err_cap, line_no, "empty key name before '='", (const char *)0);
            return false;
        }
        if (cur_mode == 1)
        {
            if (asi__is_case_eq(key, "quiet_boot"))
            {
                if (!asi__parse_bool(val, &out_plan->quiet_boot_))
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid boolean for quiet_boot: ", val);
                    return false;
                }
            }
            else if (!asi__is_case_eq(key, "hostname") && !asi__is_case_eq(key, "default_user"))
            {
                set_asi_err(err_buf, err_cap, line_no, "unknown [system] key: ", key);
                return false;
            }
            continue;
        }
        if (cur_mode == 2 && cur_svc)
        {
            if (asi__is_case_eq(key, "description"))
            {
                strncpy(cur_svc->desc_, val, sizeof(cur_svc->desc_) - 1);
            }
            else if (asi__is_case_eq(key, "command"))
            {
                if (!val[0])
                {
                    set_asi_err(err_buf, err_cap, line_no, "empty command value", (const char *)0);
                    return false;
                }
                strncpy(cur_svc->cmd_, val, sizeof(cur_svc->cmd_) - 1);
            }
            else if (asi__is_case_eq(key, "type"))
            {
                if (!asi__is_case_eq(val, "oneshot") && !asi__is_case_eq(val, "daemon") && !asi__is_case_eq(val, "interactive"))
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid service type: ", val);
                    return false;
                }
                strncpy(cur_svc->type_, val, 15);
                cur_svc->has_type_ = true;
            }
            else if (asi__is_case_eq(key, "user"))
            {
                if (!val[0])
                {
                    set_asi_err(err_buf, err_cap, line_no, "empty user value", (const char *)0);
                    return false;
                }
                if (users_text[0] && !has_users_section(users_text, val))
                {
                    set_asi_err(err_buf, err_cap, line_no, "unknown user not in users.ini: ", val);
                    return false;
                }
                strncpy(cur_svc->user_, val, 31);
            }
            else if (asi__is_case_eq(key, "gid"))
            {
                if (!asi__parse_u32(val, &cur_svc->gid_))
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid gid value: ", val);
                    return false;
                }
                cur_svc->has_gid_ = true;
            }
            else if (asi__is_case_eq(key, "after"))
            {
                strncpy(cur_svc->after_, val, 31);
            }
            else if (asi__is_case_eq(key, "stop_timeout_ms"))
            {
                u32 tms = 0;
                if (!asi__parse_u32(val, &tms) || tms > 60000U)
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid stop_timeout_ms: ", val);
                    return false;
                }
                cur_svc->stop_timeout_ms_ = tms;
            }
            else if (asi__is_case_eq(key, "restart"))
            {
                if (!asi__parse_bool(val, &cur_svc->should_restart_))
                {
                    set_asi_err(err_buf, err_cap, line_no, "invalid boolean for restart: ", val);
                    return false;
                }
            }
            else if (asi__is_case_eq(key, "enabled"))
            {
                if (!asi__parse_bool(val, &cur_svc->is_enabled_))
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
        char exe_rel[1024];
        asi__split_cmd_exe(e->cmd_, exe_rel, sizeof(exe_rel));
        const char *rel = exe_rel[0] == '/' ? exe_rel + 1 : exe_rel;
        if (e->is_enabled_ && (!exe_rel[0] || !asi__has_rel_file(rel)))
        {
            set_asi_err(err_buf, err_cap, 0, "enabled command not found: ", exe_rel);
            return false;
        }
    }
    return sort_plan_deps(out_plan, err_buf, err_cap);
}
bool asi__read_and_validate(struct asi_cfg_plan *out_plan, char *err_buf, usize err_cap)
{
    char *ini_text = (char *)malloc(ASI_MAX_CFG_BYTES);
    char *users_text = (char *)malloc(ASI_USERS_MAX_BYTES);
    if (!ini_text || !users_text)
    {
        free(ini_text);
        free(users_text);
        set_asi_err(err_buf, err_cap, 0, "out of memory reading config", (const char *)0);
        return false;
    }
    bool ok = false;
    usize ilen = 0;
    if (asi__read_rel_file(ASI_CFG_REL, ini_text, ASI_MAX_CFG_BYTES, &ilen) != 0)
    {
        set_asi_err(err_buf, err_cap, 0, "cannot read /System/Configuration/asi.ini", (const char *)0);
        goto cleanup;
    }
    users_text[0] = '\0';
    asi__read_rel_file(ASI_USERS_REL, users_text, ASI_USERS_MAX_BYTES, (usize *)0);
    if (!validate_ini(ini_text, users_text, out_plan, err_buf, err_cap))
        goto cleanup;
    char vbuf[64];
    for (int i = 0; i < out_plan->count_; i++)
    {
        struct asi_cfg_entry *e = &out_plan->svcs_[i];
        if (e->is_enabled_ && strcmp(e->user_, "root") != 0 && users_text[0])
        {
            if (ini_buf_get(users_text, e->user_, "nologin", vbuf, sizeof(vbuf)))
            {
                bool nolog = false;
                if (asi__parse_bool(vbuf, &nolog) && nolog)
                    e->is_enabled_ = false;
            }
        }
    }
    ok = true;
cleanup:
    free(ini_text);
    free(users_text);
    return ok;
}
void asi__seed_fallback_plan(struct asi_cfg_plan *plan)
{
    memset(plan, 0, sizeof(*plan));
    plan->quiet_boot_ = true;
    plan->count_ = 5;
    strcpy(plan->svcs_[0].name_, "mounts");
    strcpy(plan->svcs_[0].desc_, "Filesystem Auto-Mounter");
    strcpy(plan->svcs_[0].cmd_, "/System/Commands/mount -a");
    strcpy(plan->svcs_[0].type_, "oneshot");
    strcpy(plan->svcs_[0].user_, "root");
    plan->svcs_[0].stop_timeout_ms_ = ASI_DEFAULT_STOP_MS;
    plan->svcs_[0].is_enabled_ = true;
    strcpy(plan->svcs_[1].name_, "netcfg");
    strcpy(plan->svcs_[1].desc_, "Network Interface Configurator");
    strcpy(plan->svcs_[1].cmd_, "/System/Commands/netcfg");
    strcpy(plan->svcs_[1].type_, "oneshot");
    strcpy(plan->svcs_[1].user_, "root");
    plan->svcs_[1].stop_timeout_ms_ = ASI_DEFAULT_STOP_MS;
    plan->svcs_[1].is_enabled_ = true;
    strcpy(plan->svcs_[2].name_, "startup");
    strcpy(plan->svcs_[2].desc_, "System Startup Script");
    strcpy(plan->svcs_[2].cmd_, "/System/shell.elf /System/Configuration/startup.sh");
    strcpy(plan->svcs_[2].type_, "oneshot");
    strcpy(plan->svcs_[2].user_, "root");
    plan->svcs_[2].stop_timeout_ms_ = ASI_DEFAULT_STOP_MS;
    plan->svcs_[2].is_enabled_ = true;
    strcpy(plan->svcs_[3].name_, "console");
    strcpy(plan->svcs_[3].desc_, "Interactive User Console Session");
    strcpy(plan->svcs_[3].cmd_, "/System/shell.elf -u Common");
    strcpy(plan->svcs_[3].type_, "interactive");
    strcpy(plan->svcs_[3].user_, "Common");
    plan->svcs_[3].stop_timeout_ms_ = ASI_DEFAULT_STOP_MS;
    plan->svcs_[3].is_enabled_ = true;
    plan->svcs_[3].should_restart_ = true;
    strcpy(plan->svcs_[4].name_, "telnetd");
    strcpy(plan->svcs_[4].desc_, "Remote Telnet Terminal Daemon");
    strcpy(plan->svcs_[4].cmd_, "/System/Server/telnetd.elf");
    strcpy(plan->svcs_[4].type_, "daemon");
    strcpy(plan->svcs_[4].user_, "root");
    plan->svcs_[4].stop_timeout_ms_ = ASI_DEFAULT_STOP_MS;
    plan->svcs_[4].is_enabled_ = false;
    plan->svcs_[4].should_restart_ = true;
}
bool asi__set_ini_key(const char *section, const char *key, const char *val)
{
    char *text = (char *)malloc(ASI_MAX_CFG_BYTES);
    char *out = (char *)malloc(ASI_MAX_CFG_BYTES);
    if (!text || !out)
    {
        free(text);
        free(out);
        return false;
    }
    bool ok = false;
    usize tlen = 0;
    if (asi__read_rel_file(ASI_CFG_REL, text, ASI_MAX_CFG_BYTES, &tlen) != 0)
        goto cleanup;
    usize oi = 0;
    char cur_sec[64];
    cur_sec[0] = '\0';
    bool in_target = false;
    bool replaced = false;
    const char *p = text;
    while (*p && oi + 1280U < ASI_MAX_CFG_BYTES)
    {
        const char *ls = p;
        while (*p && *p != '\n')
            p++;
        usize raw_len = (usize)(p - ls);
        if (*p == '\n')
            p++;
        char line[1280];
        usize cp = raw_len < sizeof(line) - 1 ? raw_len : sizeof(line) - 1;
        memcpy(line, ls, cp);
        line[cp] = '\0';
        asi__trim_ws(line);
        if (line[0] == '[')
        {
            if (in_target && !replaced && oi + 64U < ASI_MAX_CFG_BYTES)
            {
                char *op = out + oi;
                char *oend = out + ASI_MAX_CFG_BYTES - 2;
                asi__fmt_str(&op, oend, key);
                asi__fmt_str(&op, oend, "=");
                asi__fmt_str(&op, oend, val);
                asi__fmt_str(&op, oend, "\n");
                oi = (usize)(op - out);
                replaced = true;
            }
            char *end = strchr(line + 1, ']');
            if (end)
            {
                *end = '\0';
                strncpy(cur_sec, line + 1, sizeof(cur_sec) - 1);
                cur_sec[sizeof(cur_sec) - 1] = '\0';
                asi__trim_ws(cur_sec);
            }
            in_target = (strcmp(cur_sec, section) == 0);
        }
        else if (in_target && line[0] != ';' && line[0] != '#')
        {
            char *eq = strchr(line, '=');
            if (eq)
            {
                *eq = '\0';
                asi__trim_ws(line);
                if (strcmp(line, key) == 0)
                {
                    char *op = out + oi;
                    char *oend = out + ASI_MAX_CFG_BYTES - 2;
                    asi__fmt_str(&op, oend, key);
                    asi__fmt_str(&op, oend, "=");
                    asi__fmt_str(&op, oend, val);
                    asi__fmt_str(&op, oend, "\n");
                    oi = (usize)(op - out);
                    replaced = true;
                    continue;
                }
            }
        }
        if (oi + raw_len + 2U < ASI_MAX_CFG_BYTES)
        {
            memcpy(out + oi, ls, raw_len);
            oi += raw_len;
            out[oi++] = '\n';
        }
    }
    if (in_target && !replaced && oi + 64U < ASI_MAX_CFG_BYTES)
    {
        char *op = out + oi;
        char *oend = out + ASI_MAX_CFG_BYTES - 2;
        asi__fmt_str(&op, oend, key);
        asi__fmt_str(&op, oend, "=");
        asi__fmt_str(&op, oend, val);
        asi__fmt_str(&op, oend, "\n");
        oi = (usize)(op - out);
        replaced = true;
    }
    if (replaced)
        ok = (asi__write_rel_atomic(ASI_CFG_TMP_TEL, ASI_CFG_REL, out, oi, 0644U) == 0);
cleanup:
    free(text);
    free(out);
    return ok;
}

// end