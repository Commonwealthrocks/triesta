// vfs_perm.c
// last updated: 26/12/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
static bool is_dev_public_writable(const char *dev_name)
{
    if (!dev_name || !dev_name[0])
        return false;
    if (vfs__strncasecmp(dev_name, "pts/", 4) == 0)
        return true;
    static const char *const pub_devs[] = {"null", "nul", "zero", "random", "urandom", "csprng", "sound", "audio", "dsp", "tty", "ptmx"};
    for (u32 i = 0; i < sizeof(pub_devs) / sizeof(pub_devs[0]); i++)
    {
        if (vfs__strcasecmp(dev_name, pub_devs[i]) == 0)
            return true;
    }
    return false;
}
static bool is_dev_root_only_read(const char *dev_name)
{
    if (!dev_name || !dev_name[0])
        return false;
    static const char *const priv_devs[] = {"console", "con", "com1", "aux", "ttys0", "kmsg", "log", "prn", "lpt1", "printer", "lp0"};
    for (u32 i = 0; i < sizeof(priv_devs) / sizeof(priv_devs[0]); i++)
    {
        if (vfs__strcasecmp(dev_name, priv_devs[i]) == 0)
            return true;
    }
    return false;
}
static bool has_stat_perm_ex(const struct stat *st, u32 req, bool is_real_id)
{
    if (!cur_task || !cur_task->is_ring3_)
        return true;
    int uid = is_real_id ? cur_task->uid_ : cur_task->euid_;
    int gid = is_real_id ? cur_task->gid_ : cur_task->egid_;
    if (uid == 0)
        return true;
    if (uid >= 0 && (u32)uid == st->uid_)
        return (((st->mode_ >> 6) & req) == req);
    if (gid == (int)st->gid_ || (!is_real_id && cur_task->gid_ == (int)st->gid_))
        return (((st->mode_ >> 3) & req) == req);
    for (int gi = 0; gi < cur_task->ngroups_ && gi < TASK_MAX_GROUPS; gi++)
    {
        if (cur_task->groups_[gi] == st->gid_)
            return (((st->mode_ >> 3) & req) == req);
    }
    return ((st->mode_ & req) == req);
}
static bool has_stat_perm(const struct stat *st, u32 req)
{
    return has_stat_perm_ex(st, req, false);
}
static int check_users_home_perm(const char *sub, u32 dir_req, u32 sub_req)
{
    if (!cur_task || !sub || !sub[0])
        return 0;
    char home_path[64];
    const char *prefix = "/Users/";
    int pos = 0;
    while (prefix[pos])
    {
        home_path[pos] = prefix[pos];
        pos++;
    }
    int i = 0;
    while (sub[i] && sub[i] != '/' && i < 31 && pos < 63)
        home_path[pos++] = sub[i++];
    home_path[pos] = '\0';
    if (i == 0)
        return 0;
    bool has_sub = (sub[i] == '/' && sub[i + 1] != '\0');
    u32 req = has_sub ? sub_req : dir_req;
    if (req == 0)
        return 0;
    struct stat st;
    if (vfs__stat_abs(home_path, &st) == 0 && st.is_dir_)
        return has_stat_perm(&st, req) ? 0 : -err_acces;
    return 0;
}
int vfs__check_dac_read(const char *safe_path)
{
    if (!cur_task || !cur_task->is_ring3_)
        return 0;
    if (cur_task->euid_ == 0)
        return 0;
    if (vfs__strcasecmp(safe_path, "/System/Configuration/users.ini") == 0)
        return -err_acces;
    if (vfs__strncasecmp(safe_path, "/dev/", 5) == 0 && is_dev_root_only_read(safe_path + 5))
        return -err_acces;
    if (vfs__strncasecmp(safe_path, "/System/Drivers/", 16) == 0 && is_dev_root_only_read(safe_path + 16))
        return -err_acces;
    if (vfs__strncasecmp(safe_path, "/Users/", 7) == 0)
        return check_users_home_perm(safe_path + 7, 4, 1);
    return 0;
}
int vfs__check_dac_write(const char *safe_path)
{
    if (!cur_task || !cur_task->is_ring3_)
        return 0;
    if (cur_task->euid_ == 0)
        return 0;
    if (vfs__strcasecmp(safe_path, "/System/Configuration/users.ini") == 0 ||
        vfs__strncasecmp(safe_path, "/System/IPC/asi.", 16) == 0 ||
        vfs__strncasecmp(safe_path, "/System/Runtime/", 16) == 0 ||
        vfs__strcasecmp(safe_path, "/System/Runtime") == 0 ||
        vfs__strncasecmp(safe_path, "/tmp/asi.", 9) == 0 ||
        vfs__strncasecmp(safe_path, "/tmp/services.status", 20) == 0)
        return -err_acces;
    if (vfs__strncasecmp(safe_path, "/System/IPC/", 12) == 0)
        return 0;
    if (vfs__strncasecmp(safe_path, "/System/Drivers/", 16) == 0)
        return is_dev_public_writable(safe_path + 16) ? 0 : -err_acces;
    if (vfs__strncasecmp(safe_path, "/dev/", 5) == 0)
        return is_dev_public_writable(safe_path + 5) ? 0 : -err_acces;
    if (vfs__strncasecmp(safe_path, "/System/Hardware/", 17) == 0 ||
        vfs__strcasecmp(safe_path, "/System/Hardware") == 0)
        return -err_acces;
    if (vfs__strncasecmp(safe_path, "/Users/", 7) == 0)
    {
        if (check_users_home_perm(safe_path + 7, 0, 1) != 0)
            return -err_acces;
    }
    const char *rel = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel);
    if (m)
    {
        bool is_ro = (m->flags_ & MNT_RDONLY) != 0;
        const char *fsname = (m->ops_ && m->ops_->name_) ? m->ops_->name_ : 0;
        bool is_writable_fs = fsname && (strcmp(fsname, "ext2") == 0 || strcmp(fsname, "ext4") == 0 || strcmp(fsname, "ramfs") == 0 || strcmp(fsname, "devpts") == 0 || strcmp(fsname, "fat32") == 0);
        vfs__mount_dec_ref(m);
        if (is_ro)
            return -err_rofs;
        if (is_writable_fs)
            return 0;
    }
    return -err_acces;
}
static int check_access_abs(const char *safe_path, int mode, bool is_real_id, bool is_need_dir)
{
    if (!safe_path || safe_path[0] != '/')
        return -err_inval;
    if ((mode & ~7) != 0)
        return -err_inval;
    const char *rel = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel);
    if (!m || !m->ops_ || !m->ops_->stat_)
    {
        if (m)
            vfs__mount_dec_ref(m);
        return -err_noent;
    }
    struct stat st;
    memset(&st, 0, sizeof(st));
    u32 mflags = m->flags_;
    int res = m->ops_->stat_(m, rel, &st);
    vfs__mount_dec_ref(m);
    if (res != 0)
        return res;
    if (is_need_dir && !st.is_dir_)
        return -err_notdir;
    if (mode == 0)
        return 0;
    if ((mode & 2) && (mflags & MNT_RDONLY))
        return -err_rofs;
    if ((mode & 1) && !st.is_dir_ && (mflags & MNT_NOEXEC))
        return -err_acces;
    int chk_uid = cur_task ? (is_real_id ? cur_task->uid_ : cur_task->euid_) : 0;
    if (!cur_task || !cur_task->is_ring3_ || chk_uid == 0)
    {
        if ((mode & 1) && !st.is_dir_ && !(st.mode_ & 0111))
            return -err_acces;
        return 0;
    }
    u32 req = 0;
    if (mode & 4)
        req |= 4;
    if (mode & 2)
        req |= 2;
    if (mode & 1)
        req |= 1;
    return has_stat_perm_ex(&st, req, is_real_id) ? 0 : -err_acces;
}
int vfs__access_abs(const char *safe_path, int mode)
{
    return check_access_abs(safe_path, mode, false, false);
}
int vfs__access(const char *path, int mode)
{
    if (!path)
        return -err_inval;
    if (path[0] == '\0')
        return -err_noent;
    if ((mode & ~7) != 0)
        return -err_inval;
    usize plen = strlen(path);
    bool is_need_dir = (plen > 1 && path[plen - 1] == '/' && !(plen == 3 && path[1] == ':'));
    char safe_path[256];
    int cres = vfs__resolve_canon(path, true, safe_path, (int)sizeof(safe_path));
    if (cres < 0)
        return cres;
    return check_access_abs(safe_path, mode, true, is_need_dir);
}

// end