// main.c
// last updated: 21/12/2026
#include "asi.h"
struct service asi_svcs__[ASI_MAX_SERVICES];
int asi_num_svcs__ = 0;
bool asi_quiet_boot__ = true;
bool asi_shutting_down__ = false;
bool asi_shutdown_reboot__ = false;
u64 asi_shutdown_deadline_ns__ = 0ULL;
const tin_startinfo *asi_si__ = (const tin_startinfo *)0;
tin_handle asi_root_h__ = TIN_HANDLE_INVALID;
void asi__print(const char *s)
{
    if (!asi_si__ || asi_si__->slots_[1] == TIN_HANDLE_INVALID || !s)
        return;
    usize out_n = 0;
    tin_io_write(asi_si__->slots_[1], s, strlen(s), &out_n);
}
void asi__fmt_u32(char **p, char *end, u32 v)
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
void asi__fmt_i32(char **p, char *end, i32 v)
{
    if (v < 0 && *p < end)
    {
        *(*p)++ = '-';
        asi__fmt_u32(p, end, (u32)(-(i64)v));
    }
    else
    {
        asi__fmt_u32(p, end, (u32)v);
    }
}
void asi__fmt_str(char **p, char *end, const char *s)
{
    while (s && *s && *p < end)
        *(*p)++ = *s++;
}
void asi__print_svc(const char *prefix, const char *name, i32 pid)
{
    char line[160];
    char *p = line;
    char *end = line + sizeof(line) - 1;
    asi__fmt_str(&p, end, prefix);
    asi__fmt_str(&p, end, name);
    asi__fmt_str(&p, end, "' [PID ");
    asi__fmt_i32(&p, end, pid);
    asi__fmt_str(&p, end, "]\n");
    *p = '\0';
    asi__print(line);
}
void asi__trim_ws(char *s)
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
void asi__strip_comment(char *s)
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
bool asi__is_case_eq(const char *a, const char *b)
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
bool asi__parse_bool(const char *s, bool *out_b)
{
    if (!s || !out_b)
        return false;
    if (asi__is_case_eq(s, "1") || asi__is_case_eq(s, "true") || asi__is_case_eq(s, "yes") || asi__is_case_eq(s, "on"))
    {
        *out_b = true;
        return true;
    }
    if (asi__is_case_eq(s, "0") || asi__is_case_eq(s, "false") || asi__is_case_eq(s, "no") || asi__is_case_eq(s, "off"))
    {
        *out_b = false;
        return true;
    }
    return false;
}
bool asi__parse_u32(const char *s, u32 *out_v)
{
    if (!s || !s[0] || !out_v)
        return false;
    u64 v = 0;
    for (usize i = 0; s[i]; i++)
    {
        if (s[i] < '0' || s[i] > '9')
            return false;
        v = v * 10ULL + (u64)(s[i] - '0');
        if (v > 0xFFFFFFFFULL)
            return false;
    }
    *out_v = (u32)v;
    return true;
}
bool asi__has_rel_file(const char *rel)
{
    tin_handle h = TIN_HANDLE_INVALID;
    if (tin_fs_open(asi_root_h__, rel, strlen(rel), TIN_OPEN_STAT_ONLY, TIN_RIGHT_STAT, 0, &h) != 0)
        return false;
    tin_handle_close(h);
    return true;
}
int asi__read_rel_file(const char *rel, char *buf, usize cap, usize *out_len)
{
    tin_handle h = TIN_HANDLE_INVALID;
    tin_status rc = tin_fs_open(asi_root_h__, rel, strlen(rel), TIN_OPEN_READ, TIN_RIGHT_READ, 0, &h);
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
static int write_rel_flags(const char *rel, const char *data, usize len, u32 mode, u32 open_flags)
{
    tin_handle h = TIN_HANDLE_INVALID;
    tin_status rc = tin_fs_open(asi_root_h__, rel, strlen(rel), open_flags, TIN_RIGHT_WRITE, mode, &h);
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
    tin_fs_chmod(asi_root_h__, rel, strlen(rel), mode);
    return 0;
}
int asi__write_rel_file(const char *rel, const char *data, usize len, u32 mode)
{
    return write_rel_flags(rel, data, len, mode, TIN_OPEN_WRITE | TIN_OPEN_CREAT | TIN_OPEN_TRUNC | TIN_OPEN_NOFOLLOW);
}
int asi__write_rel_atomic(const char *tmp_rel, const char *dst_rel, const char *data, usize len, u32 mode)
{
    tin_fs_unlink(asi_root_h__, tmp_rel, strlen(tmp_rel));
    int rc = write_rel_flags(tmp_rel, data, len, mode, TIN_OPEN_WRITE | TIN_OPEN_CREAT | TIN_OPEN_EXCL | TIN_OPEN_NOFOLLOW);
    if (rc != 0)
        return rc;
    rc = tin_fs_rename(asi_root_h__, tmp_rel, strlen(tmp_rel), asi_root_h__, dst_rel, strlen(dst_rel));
    if (rc != 0)
    {
        tin_fs_unlink(asi_root_h__, tmp_rel, strlen(tmp_rel));
        return rc;
    }
    tin_fs_chmod(asi_root_h__, dst_rel, strlen(dst_rel), mode);
    return 0;
}
static void handle_exited_service(struct service *s, u64 now_ns)
{
    if (s->state_ == _svc_stopping)
    {
        asi__finish_stop_service(s, now_ns);
        return;
    }
    tin_handle_close(s->proc_h_);
    s->proc_h_ = TIN_HANDLE_INVALID;
    s->pid_ = -1;
    if (!asi_shutting_down__ && s->is_enabled_ && s->should_restart_)
    {
        if (s->window_start_ns_ == 0 || (now_ns - s->window_start_ns_) > ASI_CRASH_WINDOW_NS)
        {
            s->window_start_ns_ = now_ns;
            s->rapid_crashes_ = 1U;
        }
        else
        {
            s->rapid_crashes_++;
        }
        if (s->rapid_crashes_ > ASI_CRASH_MAX_RAPID && strcmp(s->name_, "console") != 0)
        {
            asi__set_svc_state(s, _svc_failed);
            asi__print("asi: service crash loop limit reached, pausing respawn\n");
        }
        else
        {
            u32 shift = (s->rapid_crashes_ > 1U) ? (s->rapid_crashes_ - 1U) : 0U;
            if (shift > 4U)
                shift = 4U;
            u64 delay_ns = (200ULL * 1000000ULL) << shift;
            s->next_restart_ns_ = now_ns + delay_ns;
            asi__set_svc_state(s, _svc_restarting);
        }
        return;
    }
    asi__set_svc_state(s, s->is_enabled_ ? _svc_stopped : _svc_disabled);
}
static u64 compute_wait_timeout(u64 now_ns)
{
    u64 wait_ns = TIN_WAIT_FOREVER;
    for (int i = 0; i < asi_num_svcs__; i++)
    {
        struct service *s = &asi_svcs__[i];
        u64 target = 0;
        if (s->state_ == _svc_restarting && s->is_enabled_ && !asi_shutting_down__)
            target = s->next_restart_ns_;
        else if (s->state_ == _svc_stopping && s->proc_h_ != TIN_HANDLE_INVALID)
            target = s->stop_deadline_ns_;
        if (target == 0)
            continue;
        u64 rem = (target > now_ns) ? (target - now_ns) : 1000000ULL;
        if (wait_ns == TIN_WAIT_FOREVER || rem < wait_ns)
            wait_ns = rem;
    }
    if (asi_shutting_down__ && asi_shutdown_deadline_ns__ > 0ULL)
    {
        u64 rem = (asi_shutdown_deadline_ns__ > now_ns) ? (asi_shutdown_deadline_ns__ - now_ns) : 1000000ULL;
        if (wait_ns == TIN_WAIT_FOREVER || rem < wait_ns)
            wait_ns = rem;
    }
    return wait_ns;
}
int main(int argc, char **argv, char **envp)
{
    (void)argc;
    (void)argv;
    (void)envp;
    asi_si__ = tin_startinfo_get();
    asi_root_h__ = asi_si__ ? asi_si__->slots_[4] : TIN_HANDLE_INVALID;
    tin_handle timer_h = TIN_HANDLE_INVALID;
    tin_timer_create(0, &timer_h);
    asi__init_ctrl();
    char boot_err[256];
    boot_err[0] = '\0';
    asi__load_config(true, boot_err, sizeof(boot_err));
    if (!asi_quiet_boot__)
        asi__print("asi: ASI (A System Initializer) [should be PID 1] active\n");
    for (;;)
    {
        u64 now_ns = tin_sys_mono_ns();
        asi__poll_ctrl(now_ns);
        bool status_dirty = false;
        for (int i = asi_num_svcs__ - 1; i >= 0; i--)
        {
            struct service *s = &asi_svcs__[i];
            if (s->proc_h_ != TIN_HANDLE_INVALID)
            {
                i32 code = 0;
                if (tin_proc_exit_code(s->proc_h_, &code) == 0)
                {
                    handle_exited_service(s, now_ns);
                    status_dirty = true;
                }
                else if (asi__escalate_stop_if_due(s, now_ns))
                {
                    status_dirty = true;
                }
            }
            if (s->remove_after_stop_ && s->proc_h_ == TIN_HANDLE_INVALID)
            {
                asi__remove_service_at(i);
                status_dirty = true;
                continue;
            }
            if (s->state_ == _svc_restarting && !asi_shutting_down__ && s->is_enabled_ &&
                s->proc_h_ == TIN_HANDLE_INVALID && now_ns >= s->next_restart_ns_)
            {
                s->restart_cnt_++;
                s->proc_h_ = asi__spawn_service(s, (const char *)0, &s->pid_);
                if (s->proc_h_ == TIN_HANDLE_INVALID && strcmp(s->name_, "console") == 0)
                {
                    asi__print("asi: fatal: console failed, fallback shell\n");
                    s->proc_h_ = asi__spawn_service((const struct service *)0, "/System/shell.elf", &s->pid_);
                }
                asi__set_svc_state(s, s->proc_h_ != TIN_HANDLE_INVALID ? _svc_running : _svc_failed);
                if (!asi_quiet_boot__ && s->proc_h_ != TIN_HANDLE_INVALID)
                    asi__print_svc("asi: respawned service '", s->name_, s->pid_);
                status_dirty = true;
            }
        }
        if (status_dirty)
            asi__write_status();
        while (tin_raw_call3(60, -1, 0, 1) > 0)
        {
        }
        if (asi_shutting_down__)
        {
            bool any_alive = false;
            for (int i = 0; i < asi_num_svcs__; i++)
            {
                if (asi_svcs__[i].proc_h_ != TIN_HANDLE_INVALID)
                {
                    any_alive = true;
                    break;
                }
            }
            if (!any_alive || now_ns >= asi_shutdown_deadline_ns__)
            {
                asi__complete_power_transition(asi_shutdown_reboot__);
                asi_shutting_down__ = false;
            }
        }
        tin_handle wait_hs[ASI_MAX_SERVICES + 1];
        usize wait_cnt = 0;
        for (int i = 0; i < asi_num_svcs__; i++)
        {
            if (asi_svcs__[i].proc_h_ != TIN_HANDLE_INVALID)
                wait_hs[wait_cnt++] = asi_svcs__[i].proc_h_;
        }
        u64 wait_ns = compute_wait_timeout(now_ns);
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