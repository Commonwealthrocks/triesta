// asi_spawn.c
// last updated: 26/12/2026
#include "asi.h"
static bool tokenize_cmd(const char *cmd_line, char *exe_out, usize exe_cap, char *blob, usize blob_cap, usize *out_bi, u32 *out_argc)
{
    const char *p = cmd_line;
    usize bi = 0;
    u32 argc = 0;
    while (p && *p)
    {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        char quote = 0;
        usize tok_len = 0;
        while (*p)
        {
            if (quote)
            {
                if (*p == quote)
                {
                    quote = 0;
                    p++;
                    continue;
                }
            }
            else
            {
                if (*p == ' ' || *p == '\t')
                    break;
                if (*p == '"' || *p == '\'')
                {
                    quote = *p++;
                    continue;
                }
            }
            if (argc == 0 && exe_out && tok_len + 1 < exe_cap)
                exe_out[tok_len] = *p;
            if (blob && bi + 2 < blob_cap)
                blob[bi++] = *p;
            tok_len++;
            p++;
        }
        if (quote != 0)
            return false;
        if (argc == 0 && exe_out && exe_cap > 0)
        {
            usize end_i = tok_len < exe_cap ? tok_len : exe_cap - 1;
            exe_out[end_i] = '\0';
        }
        if (blob)
        {
            if (bi + 1 >= blob_cap)
                return false;
            blob[bi++] = '\0';
        }
        argc++;
    }
    if (out_bi)
        *out_bi = bi;
    if (out_argc)
        *out_argc = argc;
    return argc > 0;
}
bool asi__split_cmd_exe(const char *cmd, char *out_exe, usize exe_cap)
{
    if (!out_exe || exe_cap == 0)
        return false;
    out_exe[0] = '\0';
    return tokenize_cmd(cmd, out_exe, exe_cap, (char *)0, 0, (usize *)0, (u32 *)0);
}
static void build_svc_log_rel(const char *name, char *out_rel, usize cap)
{
    char *p = out_rel;
    char *end = out_rel + cap - 1;
    asi__fmt_str(&p, end, "System/Runtime/svc_");
    for (const char *s = name; s && *s && p < end; s++)
    {
        char c = *s;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        *p++ = ok ? c : '_';
    }
    asi__fmt_str(&p, end, ".log");
    *p = '\0';
}
static bool has_rel_dir(const char *abs_dir)
{
    if (!abs_dir || !abs_dir[0])
        return false;
    if (strcmp(abs_dir, "/") == 0)
        return true;
    const char *rel = (abs_dir[0] == '/') ? abs_dir + 1 : abs_dir;
    if (!rel[0])
        return true;
    tin_handle h = TIN_HANDLE_INVALID;
    if (tin_fs_open(asi_root_h__, rel, strlen(rel), TIN_OPEN_DIR | TIN_OPEN_STAT_ONLY, TIN_RIGHT_STAT, 0, &h) != 0)
        return false;
    tin_handle_close(h);
    return true;
}
void asi__set_svc_state(struct service *s, enum svc_state_enum st)
{
    s->state_ = st;
    switch (st)
    {
    case _svc_running:
        strcpy(s->status_, "running");
        break;
    case _svc_stopping:
        strcpy(s->status_, "stopping");
        break;
    case _svc_restarting:
        strcpy(s->status_, "restarting");
        break;
    case _svc_failed:
        strcpy(s->status_, "failed");
        break;
    case _svc_disabled:
        strcpy(s->status_, "disabled");
        break;
    default:
        strcpy(s->status_, "stopped");
        break;
    }
}
tin_handle asi__spawn_service(const struct service *s, const char *cmd_override, i32 *out_pid)
{
    if (out_pid)
        *out_pid = -1;
    const char *cmd_line = cmd_override ? cmd_override : (s ? s->cmd_ : (const char *)0);
    if (!cmd_line || !cmd_line[0])
        return TIN_HANDLE_INVALID;
    char blob[4096];
    usize bi = 0;
    u32 argc = 0;
    char exe_rel[1024];
    if (!tokenize_cmd(cmd_line, exe_rel, sizeof(exe_rel), blob, sizeof(blob), &bi, &argc))
        return TIN_HANDLE_INVALID;
    const char *open_rel = exe_rel[0] == '/' ? exe_rel + 1 : exe_rel;
    tin_handle exe_h = TIN_HANDLE_INVALID;
    if (tin_fs_open(asi_root_h__, open_rel, strlen(open_rel), TIN_OPEN_READ, TIN_RIGHT_READ | TIN_RIGHT_EXEC | TIN_RIGHT_STAT, 0, &exe_h) != 0)
        return TIN_HANDLE_INVALID;
    tin_handle null_h = TIN_HANDLE_INVALID;
    tin_handle log_h = TIN_HANDLE_INVALID;
    tin_spawn_inherit inh[5];
    u32 inh_n = 0;
    bool is_interactive = (!s || strcmp(s->type_, "interactive") == 0);
    if (is_interactive)
    {
        for (u32 slot = 0; slot < 5U; slot++)
        {
            if (asi_si__->slots_[slot] != TIN_HANDLE_INVALID)
            {
                inh[inh_n].src_ = asi_si__->slots_[slot];
                inh[inh_n].dst_slot_ = slot;
                inh[inh_n].rights_ = 0;
                inh_n++;
            }
        }
    }
    else
    {
        tin_fs_open(asi_root_h__, "System/Drivers/null", 19, TIN_OPEN_READ, TIN_RIGHT_READ | TIN_RIGHT_STAT | TIN_RIGHT_TRANSFER, 0, &null_h);
        if (null_h != TIN_HANDLE_INVALID)
        {
            inh[inh_n].src_ = null_h;
            inh[inh_n].dst_slot_ = 0;
            inh[inh_n].rights_ = 0;
            inh_n++;
        }
        char log_rel[96];
        build_svc_log_rel(s->name_, log_rel, sizeof(log_rel));
        tin_fs_open(asi_root_h__, log_rel, strlen(log_rel), TIN_OPEN_WRITE | TIN_OPEN_CREAT | TIN_OPEN_APPEND | TIN_OPEN_NOFOLLOW, TIN_RIGHT_WRITE | TIN_RIGHT_READ | TIN_RIGHT_STAT | TIN_RIGHT_TRANSFER, 0640U, &log_h);
        tin_handle out_src = (log_h != TIN_HANDLE_INVALID) ? log_h : null_h;
        if (out_src != TIN_HANDLE_INVALID)
        {
            for (u32 slot = 1U; slot <= 2U; slot++)
            {
                inh[inh_n].src_ = out_src;
                inh[inh_n].dst_slot_ = slot;
                inh[inh_n].rights_ = 0;
                inh_n++;
            }
        }
        for (u32 slot = 3U; slot < 5U; slot++)
        {
            if (asi_si__->slots_[slot] != TIN_HANDLE_INVALID)
            {
                inh[inh_n].src_ = asi_si__->slots_[slot];
                inh[inh_n].dst_slot_ = slot;
                inh[inh_n].rights_ = 0;
                inh_n++;
            }
        }
    }
    u32 uid = 0;
    u32 gid = 0;
    char home_dir[512];
    strcpy(home_dir, "/");
    if (s && s->user_[0])
    {
        char *users_text = (char *)malloc(ASI_USERS_MAX_BYTES);
        if (!users_text)
        {
            tin_handle_close(exe_h);
            if (null_h != TIN_HANDLE_INVALID)
                tin_handle_close(null_h);
            if (log_h != TIN_HANDLE_INVALID)
                tin_handle_close(log_h);
            return TIN_HANDLE_INVALID;
        }
        users_text[0] = '\0';
        asi__read_rel_file(ASI_USERS_REL, users_text, ASI_USERS_MAX_BYTES, (usize *)0);
        bool is_cred_ok = asi__lookup_user_cred(users_text, s->user_, &uid, &gid, home_dir, sizeof(home_dir));
        free(users_text);
        if (!is_cred_ok)
        {
            tin_handle_close(exe_h);
            if (null_h != TIN_HANDLE_INVALID)
                tin_handle_close(null_h);
            if (log_h != TIN_HANDLE_INVALID)
                tin_handle_close(log_h);
            return TIN_HANDLE_INVALID;
        }
        if (s->has_gid_)
            gid = s->gid_;
    }
    tin_spawn_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.size_ = sizeof(opts);
    opts.flags_ = TIN_SPAWN_SETCRED | TIN_SPAWN_NEW_PGROUP;
    opts.profile_ = 0;
    opts.argc_ = argc;
    opts.argv_blob_ = blob;
    opts.argv_blob_len_ = bi;
    opts.inherit_ = inh;
    opts.inherit_count_ = inh_n;
    opts.uid_ = uid;
    opts.gid_ = gid;
    if (has_rel_dir(home_dir))
    {
        opts.flags_ |= TIN_SPAWN_SETCWD;
        opts.cwd_ = home_dir;
        opts.cwd_len_ = strlen(home_dir);
    }
    tin_handle proc_h = TIN_HANDLE_INVALID;
    tin_status rc = tin_proc_spawn(exe_h, &opts, &proc_h);
    tin_handle_close(exe_h);
    if (null_h != TIN_HANDLE_INVALID)
        tin_handle_close(null_h);
    if (log_h != TIN_HANDLE_INVALID)
        tin_handle_close(log_h);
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
void asi__request_stop_service(struct service *s, u64 now_ns, bool restart_after, bool remove_after)
{
    s->restart_after_stop_ = restart_after;
    s->remove_after_stop_ = remove_after;
    if (s->proc_h_ == TIN_HANDLE_INVALID)
    {
        asi__finish_stop_service(s, now_ns);
        return;
    }
    asi__print_svc("asi: sending SIGTERM to '", s->name_, s->pid_);
    tin_proc_signal(s->proc_h_, TIN_SIG_TERM, TIN_SIG_GROUP);
    u32 timeout_ms = s->stop_timeout_ms_ ? s->stop_timeout_ms_ : ASI_DEFAULT_STOP_MS;
    s->stop_deadline_ns_ = now_ns + (u64)timeout_ms * 1000000ULL;
    asi__set_svc_state(s, _svc_stopping);
}
bool asi__escalate_stop_if_due(struct service *s, u64 now_ns)
{
    if (s->state_ != _svc_stopping || s->proc_h_ == TIN_HANDLE_INVALID)
        return false;
    if (now_ns < s->stop_deadline_ns_)
        return false;
    asi__print_svc("asi: stop grace expired; SIGKILL '", s->name_, s->pid_);
    tin_proc_signal(s->proc_h_, TIN_SIG_KILL, TIN_SIG_GROUP);
    tin_proc_kill(s->proc_h_);
    tin_handle_close(s->proc_h_);
    s->proc_h_ = TIN_HANDLE_INVALID;
    s->pid_ = -1;
    asi__finish_stop_service(s, now_ns);
    return true;
}
void asi__finish_stop_service(struct service *s, u64 now_ns)
{
    (void)now_ns;
    if (s->proc_h_ != TIN_HANDLE_INVALID)
    {
        tin_handle_close(s->proc_h_);
        s->proc_h_ = TIN_HANDLE_INVALID;
    }
    s->pid_ = -1;
    s->stop_deadline_ns_ = 0;
    s->next_restart_ns_ = 0;
    bool want_restart = s->restart_after_stop_;
    s->restart_after_stop_ = false;
    if (want_restart && !asi_shutting_down__)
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
        }
        return;
    }
    asi__set_svc_state(s, s->is_enabled_ ? _svc_stopped : _svc_disabled);
}

// end