// asi_ctrl.c
// last updated: 26/12/2026
#include "asi.h"
static char ctrl_rx_buf__[4096];
static usize ctrl_rx_len__ = 0;
struct service *asi__find_service(const char *name)
{
    for (int i = 0; i < asi_num_svcs__; i++)
    {
        if (strcmp(asi_svcs__[i].name_, name) == 0)
            return &asi_svcs__[i];
    }
    return (struct service *)0;
}
struct service *asi__get_or_add_service(const char *name)
{
    struct service *s = asi__find_service(name);
    if (s)
        return s;
    if (asi_num_svcs__ >= ASI_MAX_SERVICES)
        return (struct service *)0;
    s = &asi_svcs__[asi_num_svcs__++];
    memset(s, 0, sizeof(*s));
    strncpy(s->name_, name, 31);
    s->pid_ = -1;
    s->stop_timeout_ms_ = ASI_DEFAULT_STOP_MS;
    asi__set_svc_state(s, _svc_stopped);
    return s;
}
void asi__remove_service_at(int idx)
{
    if (idx < 0 || idx >= asi_num_svcs__)
        return;
    for (int i = idx; i + 1 < asi_num_svcs__; i++)
        asi_svcs__[i] = asi_svcs__[i + 1];
    asi_num_svcs__--;
}
void asi__write_status(void)
{
    usize out_cap = 65536U;
    char *out = (char *)malloc(out_cap);
    if (!out)
        return;
    char *p = out;
    char *end = out + out_cap - 1U;
    for (int i = 0; i < asi_num_svcs__; i++)
    {
        struct service *s = &asi_svcs__[i];
        asi__fmt_str(&p, end, "NAME=");
        asi__fmt_str(&p, end, s->name_);
        asi__fmt_str(&p, end, "|STATUS=");
        asi__fmt_str(&p, end, s->status_);
        asi__fmt_str(&p, end, "|PID=");
        asi__fmt_i32(&p, end, s->pid_);
        asi__fmt_str(&p, end, "|RESTART=");
        asi__fmt_u32(&p, end, s->should_restart_ ? 1U : 0U);
        asi__fmt_str(&p, end, "|ENABLED=");
        asi__fmt_u32(&p, end, s->is_enabled_ ? 1U : 0U);
        asi__fmt_str(&p, end, "|TYPE=");
        asi__fmt_str(&p, end, s->type_);
        asi__fmt_str(&p, end, "|USER=");
        asi__fmt_str(&p, end, s->user_);
        asi__fmt_str(&p, end, "|DESC=");
        asi__fmt_str(&p, end, s->desc_);
        asi__fmt_str(&p, end, "|CMD=");
        asi__fmt_str(&p, end, s->cmd_);
        asi__fmt_str(&p, end, "\n");
    }
    *p = '\0';
    asi__write_rel_atomic(ASI_STATUS_TMP_REL, ASI_STATUS_REL, out, (usize)(p - out), 0644U);
    free(out);
}
static void apply_entry_to_service(struct service *s, const struct asi_cfg_entry *e, const char *users_text)
{
    strcpy(s->desc_, e->desc_);
    strcpy(s->cmd_, e->cmd_);
    strcpy(s->type_, e->type_);
    strcpy(s->user_, e->user_);
    strcpy(s->after_, e->after_);
    s->stop_timeout_ms_ = e->stop_timeout_ms_;
    s->should_restart_ = e->should_restart_;
    s->is_enabled_ = e->is_enabled_;
    s->seen_in_cfg_ = true;
    if (!asi__lookup_user_cred(users_text, s->user_, &s->uid_, &s->gid_, (char *)0, 0))
    {
        s->uid_ = 65534U;
        s->gid_ = 65534U;
        s->is_enabled_ = false;
    }
    s->has_gid_ = e->has_gid_;
    if (e->has_gid_)
        s->gid_ = e->gid_;
}
bool asi__load_config(bool is_initial, char *out_err, usize err_cap)
{
    struct asi_cfg_plan *plan = (struct asi_cfg_plan *)malloc(sizeof(struct asi_cfg_plan));
    if (!plan)
        return false;
    if (!asi__read_and_validate(plan, out_err, err_cap))
    {
        if (!is_initial)
        {
            free(plan);
            return false;
        }
        asi__print(out_err);
        asi__print("asi: falling back to safe defaults\n");
        asi__seed_fallback_plan(plan);
    }
    char *users_text = (char *)malloc(ASI_USERS_MAX_BYTES);
    if (users_text)
    {
        users_text[0] = '\0';
        asi__read_rel_file(ASI_USERS_REL, users_text, ASI_USERS_MAX_BYTES, (usize *)0);
    }
    asi_quiet_boot__ = plan->quiet_boot_;
    for (int i = 0; i < asi_num_svcs__; i++)
        asi_svcs__[i].seen_in_cfg_ = false;
    for (int i = 0; i < plan->count_; i++)
    {
        struct asi_cfg_entry *e = &plan->svcs_[i];
        struct service *s = asi__get_or_add_service(e->name_);
        if (s)
            apply_entry_to_service(s, e, users_text ? users_text : "");
    }
    free(users_text);
    free(plan);
    u64 now_ns = tin_sys_mono_ns();
    if (is_initial)
    {
        const char *phases[3] = {"oneshot", "daemon", "interactive"};
        for (int p = 0; p < 3; p++)
        {
            for (int i = 0; i < asi_num_svcs__; i++)
            {
                struct service *s = &asi_svcs__[i];
                if (strcmp(s->type_, phases[p]) != 0)
                    continue;
                if (!s->is_enabled_)
                {
                    s->proc_h_ = TIN_HANDLE_INVALID;
                    s->pid_ = -1;
                    asi__set_svc_state(s, _svc_disabled);
                }
                else if (p == 0)
                {
                    bool need_startup = (strcmp(s->name_, "startup") == 0);
                    bool has_startup = (!need_startup ||
                                        asi__has_rel_file("System/Configuration/startup.sh") ||
                                        asi__has_rel_file("System/Configuration/startup.bat"));
                    if (has_startup)
                    {
                        tin_handle oh = asi__spawn_service(s, (const char *)0, (i32 *)0);
                        if (oh != TIN_HANDLE_INVALID)
                        {
                            usize idx = 0;
                            tin_wait(&oh, 1, 10000000000ULL, &idx);
                            tin_handle_close(oh);
                        }
                    }
                    s->proc_h_ = TIN_HANDLE_INVALID;
                    s->pid_ = -1;
                    asi__set_svc_state(s, _svc_stopped);
                }
                else
                {
                    s->proc_h_ = asi__spawn_service(s, (const char *)0, &s->pid_);
                    if (s->proc_h_ != TIN_HANDLE_INVALID)
                    {
                        asi__set_svc_state(s, _svc_running);
                        if (p == 1 && !asi_quiet_boot__)
                            asi__print_svc("asi: spawned daemon '", s->name_, s->pid_);
                    }
                    else
                    {
                        s->pid_ = -1;
                        asi__set_svc_state(s, _svc_failed);
                    }
                }
                asi__write_status();
            }
        }
        return true;
    }
    for (int i = asi_num_svcs__ - 1; i >= 0; i--)
    {
        struct service *s = &asi_svcs__[i];
        if (s->seen_in_cfg_)
            continue;
        if (s->proc_h_ != TIN_HANDLE_INVALID)
            asi__request_stop_service(s, now_ns, false, true);
        else
            asi__remove_service_at(i);
    }
    for (int i = 0; i < asi_num_svcs__; i++)
    {
        struct service *s = &asi_svcs__[i];
        if (!s->seen_in_cfg_)
            continue;
        if (s->is_enabled_)
        {
            s->next_restart_ns_ = 0;
            if (s->state_ == _svc_restarting)
                asi__set_svc_state(s, _svc_stopped);
            if (s->proc_h_ == TIN_HANDLE_INVALID && strcmp(s->type_, "oneshot") != 0)
            {
                s->proc_h_ = asi__spawn_service(s, (const char *)0, &s->pid_);
                if (s->proc_h_ != TIN_HANDLE_INVALID)
                {
                    asi__set_svc_state(s, _svc_running);
                    asi__print_svc("asi: started service '", s->name_, s->pid_);
                }
                else
                {
                    s->pid_ = -1;
                    asi__set_svc_state(s, _svc_failed);
                }
            }
        }
        else if (s->proc_h_ != TIN_HANDLE_INVALID && s->state_ != _svc_stopping)
        {
            asi__request_stop_service(s, now_ns, false, false);
        }
        else if (s->proc_h_ == TIN_HANDLE_INVALID)
        {
            asi__set_svc_state(s, _svc_disabled);
        }
    }
    asi__write_status();
    return true;
}
static void send_reply(const char *tag, const char *msg)
{
    char rel[64];
    char *p = rel;
    char *end = rel + sizeof(rel) - 1;
    asi__fmt_str(&p, end, ASI_IPC_REPLY_PREFIX);
    if (tag && tag[0])
    {
        asi__fmt_str(&p, end, ".");
        asi__fmt_str(&p, end, tag);
    }
    *p = '\0';
    tin_fs_unlink(asi_root_h__, rel, strlen(rel));
    asi__write_rel_file(rel, msg, strlen(msg), 0600U);
}
static void dispatch_cmd_line(char *line, u64 now_ns)
{
    asi__trim_ws(line);
    if (!line[0])
        return;
    const char *tag = (const char *)0;
    char *cmd = line;
    char *colon = strchr(line, ':');
    if (colon)
    {
        bool digits = (colon > line);
        for (char *q = line; q < colon; q++)
        {
            if (*q < '0' || *q > '9')
            {
                digits = false;
                break;
            }
        }
        if (digits)
        {
            *colon = '\0';
            tag = line;
            cmd = colon + 1;
            asi__trim_ws(cmd);
        }
    }
    if (strcmp(cmd, "CHECK") == 0)
    {
        struct asi_cfg_plan *plan = (struct asi_cfg_plan *)malloc(sizeof(struct asi_cfg_plan));
        char err[256];
        if (plan && asi__read_and_validate(plan, err, sizeof(err)))
            send_reply(tag, "OK\n");
        else
            send_reply(tag, plan ? err : "asi: out of memory\n");
        free(plan);
        return;
    }
    if (strcmp(cmd, "RELOAD") == 0)
    {
        char err[256];
        err[0] = '\0';
        asi__print("asi: control command -> RELOAD\n");
        if (asi__load_config(false, err, sizeof(err)))
            send_reply(tag, "OK\n");
        else
        {
            asi__print(err);
            send_reply(tag, err);
        }
        return;
    }
    if (strcmp(cmd, "SHUTDOWN") == 0 || strcmp(cmd, "REBOOT") == 0)
    {
        bool is_reboot = (strcmp(cmd, "REBOOT") == 0);
        asi__print(is_reboot ? "asi: initiating clean service shutdown for reboot\n"
                             : "asi: initiating clean service shutdown\n");
        asi_shutting_down__ = true;
        asi_shutdown_reboot__ = is_reboot;
        asi_shutdown_deadline_ns__ = now_ns + 5000000000ULL;
        for (int i = asi_num_svcs__ - 1; i >= 0; i--)
        {
            struct service *s = &asi_svcs__[i];
            if (s->proc_h_ != TIN_HANDLE_INVALID && s->state_ != _svc_stopping)
                asi__request_stop_service(s, now_ns, false, false);
        }
        asi__write_status();
        send_reply(tag, "OK\n");
        return;
    }
    bool is_start = (strncmp(cmd, "START ", 6) == 0);
    bool is_stop = (strncmp(cmd, "STOP ", 5) == 0);
    bool is_restart = (strncmp(cmd, "RESTART ", 8) == 0);
    bool is_enable = (strncmp(cmd, "ENABLE ", 7) == 0);
    bool is_disable = (strncmp(cmd, "DISABLE ", 8) == 0);
    if (!is_start && !is_stop && !is_restart && !is_enable && !is_disable)
    {
        send_reply(tag, "asi: unknown control command\n");
        return;
    }
    usize off = is_start ? 6U : (is_stop ? 5U : (is_enable ? 7U : 8U));
    char *target = cmd + off;
    asi__trim_ws(target);
    struct service *s = asi__find_service(target);
    if (!s)
    {
        send_reply(tag, "asi: service not found\n");
        return;
    }
    char sec[64];
    char *sp = sec;
    asi__fmt_str(&sp, sec + sizeof(sec) - 1, "service:");
    asi__fmt_str(&sp, sec + sizeof(sec) - 1, s->name_);
    *sp = '\0';
    s->rapid_crashes_ = 0;
    s->window_start_ns_ = 0;
    s->next_restart_ns_ = 0;
    if (is_enable)
    {
        s->is_enabled_ = true;
        if (!asi__set_ini_key(sec, "enabled", "1"))
        {
            send_reply(tag, "asi: failed updating asi.ini\n");
            return;
        }
        if (s->proc_h_ == TIN_HANDLE_INVALID && s->state_ == _svc_disabled)
            asi__set_svc_state(s, _svc_stopped);
    }
    else if (is_disable)
    {
        s->is_enabled_ = false;
        if (!asi__set_ini_key(sec, "enabled", "0"))
        {
            send_reply(tag, "asi: failed updating asi.ini\n");
            return;
        }
        if (s->proc_h_ == TIN_HANDLE_INVALID && s->state_ == _svc_stopped)
            asi__set_svc_state(s, _svc_disabled);
    }
    else if (is_start)
    {
        if (s->proc_h_ == TIN_HANDLE_INVALID)
        {
            s->proc_h_ = asi__spawn_service(s, (const char *)0, &s->pid_);
            if (s->proc_h_ != TIN_HANDLE_INVALID)
            {
                asi__set_svc_state(s, _svc_running);
                asi__print_svc("asi: started service '", s->name_, s->pid_);
            }
            else
            {
                asi__set_svc_state(s, _svc_failed);
                asi__write_status();
                send_reply(tag, "asi: failed to spawn service\n");
                return;
            }
        }
    }
    else if (is_stop)
    {
        if (s->proc_h_ != TIN_HANDLE_INVALID && s->state_ != _svc_stopping)
            asi__request_stop_service(s, now_ns, false, false);
        else if (s->proc_h_ == TIN_HANDLE_INVALID)
            asi__set_svc_state(s, s->is_enabled_ ? _svc_stopped : _svc_disabled);
    }
    else if (is_restart)
    {
        if (s->proc_h_ != TIN_HANDLE_INVALID)
            asi__request_stop_service(s, now_ns, true, false);
        else
        {
            s->proc_h_ = asi__spawn_service(s, (const char *)0, &s->pid_);
            if (s->proc_h_ != TIN_HANDLE_INVALID)
            {
                asi__set_svc_state(s, _svc_running);
                asi__print_svc("asi: restarted service '", s->name_, s->pid_);
            }
            else
            {
                asi__set_svc_state(s, _svc_failed);
                asi__write_status();
                send_reply(tag, "asi: failed to restart service\n");
                return;
            }
        }
    }
    asi__write_status();
    send_reply(tag, "OK\n");
}
void asi__init_ctrl(void)
{
    tin_fs_mkdir(asi_root_h__, ASI_RUNTIME_DIR_REL, strlen(ASI_RUNTIME_DIR_REL), 0755U);
    tin_handle h = TIN_HANDLE_INVALID;
    if (tin_fs_open(asi_root_h__, ASI_IPC_CTRL_REL, strlen(ASI_IPC_CTRL_REL), TIN_OPEN_READ | TIN_OPEN_CREAT | TIN_OPEN_NOFOLLOW, TIN_RIGHT_READ | TIN_RIGHT_WRITE, 0600U, &h) == 0)
        tin_handle_close(h);
}
void asi__complete_power_transition(bool is_reboot)
{
    asi__print("asi: syncing and unmounting filesystems...\n");
    if (asi_root_h__ != TIN_HANDLE_INVALID)
        tin_fs_sync(asi_root_h__);
    char *storage_buf = (char *)malloc(65536U);
    usize slen = 0;
    if (storage_buf && asi__read_rel_file("System/Drivers/storage", storage_buf, 65536U, &slen) == 0)
    {
        const char *p = storage_buf;
        while (*p)
        {
            const char *nl = strchr(p, '\n');
            usize llen = nl ? (usize)(nl - p) : strlen(p);
            if (llen > 6 && strncmp(p, "mount:", 6) == 0)
            {
                char mp[256];
                usize off = 6;
                while (off < llen && (p[off] == ' ' || p[off] == '\t'))
                    off++;
                usize mlen = llen - off;
                if (mlen > 0 && mlen < sizeof(mp))
                {
                    memcpy(mp, p + off, mlen);
                    mp[mlen] = '\0';
                    asi__trim_ws(mp);
                    if (mp[0] && strcmp(mp, "/") != 0)
                        tin_sys_umount(mp, strlen(mp));
                }
            }
            if (!nl)
                break;
            p = nl + 1;
        }
    }
    free(storage_buf);
    if (asi_root_h__ != TIN_HANDLE_INVALID)
        tin_fs_sync(asi_root_h__);
    const char *act = is_reboot ? "reboot\n" : "poweroff\n";
    tin_handle ph = TIN_HANDLE_INVALID;
    if (tin_fs_open(asi_root_h__, "System/Hardware/power/state", 27, TIN_OPEN_WRITE, TIN_RIGHT_WRITE, 0, &ph) == 0)
    {
        usize out_n = 0;
        tin_io_write(ph, act, strlen(act), &out_n);
        tin_handle_close(ph);
    }
}
void asi__poll_ctrl(u64 now_ns)
{
    tin_handle ch = TIN_HANDLE_INVALID;
    if (tin_fs_open(asi_root_h__, ASI_IPC_CTRL_REL, strlen(ASI_IPC_CTRL_REL), TIN_OPEN_READ, TIN_RIGHT_READ, 0, &ch) == 0)
    {
        while (ctrl_rx_len__ + 1 < sizeof(ctrl_rx_buf__))
        {
            usize step = 0;
            tin_status rc = tin_io_read(ch, ctrl_rx_buf__ + ctrl_rx_len__, sizeof(ctrl_rx_buf__) - 1 - ctrl_rx_len__, &step);
            if (rc != 0 || step == 0)
                break;
            ctrl_rx_len__ += step;
        }
        tin_handle_close(ch);
        ctrl_rx_buf__[ctrl_rx_len__] = '\0';
        for (;;)
        {
            char *nl = strchr(ctrl_rx_buf__, '\n');
            if (!nl)
                break;
            *nl = '\0';
            char line[1024];
            strncpy(line, ctrl_rx_buf__, sizeof(line) - 1);
            line[sizeof(line) - 1] = '\0';
            usize rem = ctrl_rx_len__ - (usize)(nl + 1 - ctrl_rx_buf__);
            if (rem > 0)
                memmove(ctrl_rx_buf__, nl + 1, rem);
            ctrl_rx_len__ = rem;
            ctrl_rx_buf__[ctrl_rx_len__] = '\0';
            dispatch_cmd_line(line, now_ns);
        }
    }
}

// end