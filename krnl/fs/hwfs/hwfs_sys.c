// hwfs_sys.c
// last updated: 21/12/2026
#include "hwfs_internal.h"
#include "posix/errno.h"
#include "core/task.h"
#include "dlib/string.h"
#include "drivers/video.h"
#include "version.h"
extern volatile u64 timer_ticks__;
extern int sys_tz_offset__;
extern void posix__fetch_policy_summary(bool *out_enabled, bool *out_allow_unpriv, bool *out_req_hash);
extern u64 sys_poweroff_handler(u64 arg1, u64 arg2, u64 arg3);
static const char *const scr_files__[] = {
    "width", "height", "bpp", "pitch", "fb_addr", "status"};
static const char *const kern_files__[] = {
    "hostname", "tz_offset", "version", "uptime", "posix_policy"};
static bool is_in_list(const char *s, const char *const *list, u32 n)
{
    for (u32 i = 0; i < n; i++)
    {
        if (hw__strcasecmp(s, list[i]) == 0)
            return true;
    }
    return false;
}
int hwfs__screen_read(const char *sub, struct hw_buf *out)
{
    u64 phys = 0;
    u32 w = 0;
    u32 h = 0;
    u32 pitch = 0;
    u32 bpp = 0;
    video__fetch_fb_info(&phys, 0, &w, &h, &pitch, &bpp);
    if (hw__strcasecmp(sub, "width") == 0)
        hw__buf_u64(out, phys ? w : 0U, 10, 0, false);
    else if (hw__strcasecmp(sub, "height") == 0)
        hw__buf_u64(out, phys ? h : 0U, 10, 0, false);
    else if (hw__strcasecmp(sub, "bpp") == 0)
        hw__buf_u64(out, phys ? bpp : 0U, 10, 0, false);
    else if (hw__strcasecmp(sub, "pitch") == 0)
        hw__buf_u64(out, phys ? pitch : 0U, 10, 0, false);
    else if (hw__strcasecmp(sub, "fb_addr") == 0)
    {
        bool is_unpriv = (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0);
        hw__buf_app(out, "0x");
        hw__buf_u64(out, is_unpriv ? 0ULL : phys, 16, 8, false);
    }
    else if (hw__strcasecmp(sub, "status") == 0)
        hw__buf_app(out, phys ? "active" : "headless");
    else
        return -err_noent;
    hw__buf_app(out, "\n");
    return 0;
}
int hwfs__screen_stat(const char *sub, struct stat *st)
{
    if (!sub || sub[0] == '\0')
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    if (!is_in_list(sub, scr_files__, sizeof(scr_files__) / sizeof(scr_files__[0])))
        return -err_noent;
    st->is_dir_ = 0;
    st->mode_ = 0100444U;
    return 0;
}
int hwfs__screen_readdir(const char *sub, struct vfs_dirent *entries, int max_entries)
{
    u32 n = sizeof(scr_files__) / sizeof(scr_files__[0]);
    if (sub && sub[0] != '\0')
        return is_in_list(sub, scr_files__, n) ? -err_notdir : -err_noent;
    int cnt = hw__add_dir_hdr(entries, max_entries);
    for (u32 i = 0; i < n; i++)
        hw__add_ent(entries, max_entries, &cnt, scr_files__[i], false);
    return cnt;
}
int hwfs__power_read(const char *sub, struct hw_buf *out)
{
    if (hw__strcasecmp(sub, "state") != 0)
        return -err_noent;
    hw__buf_app(out, "online\n");
    return 0;
}
int hwfs__power_write(const char *sub, const u8 *buf, u32 sz)
{
    if (hw__strcasecmp(sub, "state") != 0)
        return -err_noent;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        return -err_acces;
    char cmd[32];
    u32 len = (sz < sizeof(cmd) - 1) ? sz : (u32)(sizeof(cmd) - 1);
    memcpy(cmd, buf, len);
    cmd[len] = '\0';
    while (len > 0 && (cmd[len - 1] == '\n' || cmd[len - 1] == '\r' || cmd[len - 1] == ' ' || cmd[len - 1] == '\t'))
        cmd[--len] = '\0';
    if (hw__strcasecmp(cmd, "poweroff") == 0 || hw__strcasecmp(cmd, "off") == 0)
        sys_poweroff_handler(0, 0, 0);
    else if (hw__strcasecmp(cmd, "reboot") == 0)
        sys_poweroff_handler(1, 0, 0);
    else
        return -err_inval;
    return (int)sz;
}
int hwfs__power_stat(const char *sub, struct stat *st, hw_write_fn *out_wr)
{
    if (!sub || sub[0] == '\0')
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    if (hw__strcasecmp(sub, "state") != 0)
        return -err_noent;
    st->is_dir_ = 0;
    st->mode_ = 0100644U;
    if (out_wr)
        *out_wr = hwfs__power_write;
    return 0;
}
int hwfs__power_readdir(const char *sub, struct vfs_dirent *entries, int max_entries)
{
    if (sub && sub[0] != '\0')
        return (hw__strcasecmp(sub, "state") == 0) ? -err_notdir : -err_noent;
    int cnt = hw__add_dir_hdr(entries, max_entries);
    hw__add_ent(entries, max_entries, &cnt, "state", false);
    return cnt;
}
int hwfs__kern_read(const char *sub, struct hw_buf *out)
{
    if (hw__strcasecmp(sub, "hostname") == 0)
    {
        hw__buf_app(out, kernel__fetch_hostname());
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(sub, "tz_offset") == 0)
    {
        if (sys_tz_offset__ < 0)
        {
            hw__buf_app(out, "-");
            hw__buf_u64(out, (u64)(-sys_tz_offset__), 10, 0, false);
        }
        else
        {
            hw__buf_u64(out, (u64)sys_tz_offset__, 10, 0, false);
        }
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(sub, "version") == 0)
    {
        hw__buf_app(out, _OS_NAME " ");
        hw__buf_app(out, KERNEL_REL " ");
        hw__buf_app(out, TRIESTA_ARCH "\n");
        return 0;
    }
    if (hw__strcasecmp(sub, "uptime") == 0)
    {
        u64 sec = timer_ticks__ / 250ULL;
        hw__buf_u64(out, sec, 10, 0, false);
        hw__buf_app(out, "\n");
        return 0;
    }
    if (hw__strcasecmp(sub, "posix_policy") == 0)
    {
        bool en = false;
        bool unpriv = false;
        bool hash = false;
        posix__fetch_policy_summary(&en, &unpriv, &hash);
        hw__buf_app(out, "enabled=");
        hw__buf_app(out, en ? "1" : "0");
        hw__buf_app(out, " allow_unpriv=");
        hw__buf_app(out, unpriv ? "1" : "0");
        hw__buf_app(out, " require_hash=");
        hw__buf_app(out, hash ? "1\n" : "0\n");
        return 0;
    }
    return -err_noent;
}
int hwfs__kern_write(const char *sub, const u8 *buf, u32 sz)
{
    if (hw__strcasecmp(sub, "hostname") == 0)
    {
        char name[65];
        u32 len = (sz < 64U) ? sz : 64U;
        memcpy(name, buf, len);
        name[len] = '\0';
        while (len > 0 && (name[len - 1] == '\n' || name[len - 1] == '\r' || name[len - 1] == ' ' || name[len - 1] == '\t'))
            name[--len] = '\0';
        if (len == 0)
            return -err_inval;
        kernel__set_hostname(name);
        return (int)sz;
    }
    if (hw__strcasecmp(sub, "tz_offset") == 0)
    {
        int sign = 1;
        int val = 0;
        u32 i = 0;
        while (i < sz && (buf[i] == ' ' || buf[i] == '\t'))
            i++;
        if (i < sz && buf[i] == '+')
        {
            i++;
        }
        else if (i < sz && buf[i] == '-')
        {
            sign = -1;
            i++;
        }
        if (i >= sz || buf[i] < '0' || buf[i] > '9')
            return -err_inval;
        while (i < sz && buf[i] >= '0' && buf[i] <= '9')
        {
            val = val * 10 + (buf[i] - '0');
            i++;
        }
        val *= sign;
        if (val < -12 || val > 14)
            return -err_inval;
        sys_tz_offset__ = val;
        return (int)sz;
    }
    return -err_acces;
}
int hwfs__kern_stat(const char *sub, struct stat *st, hw_write_fn *out_wr)
{
    if (!sub || sub[0] == '\0')
    {
        st->is_dir_ = 1;
        st->mode_ = 0040555U;
        return 0;
    }
    if (!is_in_list(sub, kern_files__, sizeof(kern_files__) / sizeof(kern_files__[0])))
        return -err_noent;
    st->is_dir_ = 0;
    bool rw = (hw__strcasecmp(sub, "hostname") == 0 || hw__strcasecmp(sub, "tz_offset") == 0);
    st->mode_ = rw ? 0100644U : 0100444U;
    if (rw && out_wr)
        *out_wr = hwfs__kern_write;
    return 0;
}
int hwfs__kern_readdir(const char *sub, struct vfs_dirent *entries, int max_entries)
{
    u32 n = sizeof(kern_files__) / sizeof(kern_files__[0]);
    if (sub && sub[0] != '\0')
        return is_in_list(sub, kern_files__, n) ? -err_notdir : -err_noent;
    int cnt = hw__add_dir_hdr(entries, max_entries);
    for (u32 i = 0; i < n; i++)
        hw__add_ent(entries, max_entries, &cnt, kern_files__[i], false);
    return cnt;
}

// end