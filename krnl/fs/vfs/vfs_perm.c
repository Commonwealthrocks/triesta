// vfs_perm.c
// last updated: 01/12/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
static bool is_dev_public_writable(const char *dev_name)
{
    if (!dev_name || !dev_name[0])
        return false;
    if (vfs__strncasecmp(dev_name, "pts/", 4) == 0)
        return true;
    static const char *const pub_devs[] = {
        "null", "nul", "zero", "random", "urandom", "csprng",
        "sound", "audio", "dsp", "tty", "ptmx", "console", "con"};
    for (u32 i = 0; i < sizeof(pub_devs) / sizeof(pub_devs[0]); i++)
    {
        if (vfs__strcasecmp(dev_name, pub_devs[i]) == 0)
            return true;
    }
    return false;
}
static bool is_users_home_owner(const char *sub)
{
    if (!cur_task || !sub || !sub[0])
        return false;
    char target_owner[32];
    int i = 0;
    while (sub[i] && sub[i] != '/' && i < 31)
    {
        target_owner[i] = sub[i];
        i++;
    }
    target_owner[i] = '\0';
    if (!target_owner[0])
        return false;
    char home_path[64];
    const char *prefix = "/Users/";
    int pos = 0;
    while (prefix[pos])
    {
        home_path[pos] = prefix[pos];
        pos++;
    }
    int j = 0;
    while (target_owner[j] && pos < 63)
        home_path[pos++] = target_owner[j++];
    home_path[pos] = '\0';
    struct stat st;
    if (vfs__stat_abs(home_path, &st) == 0 && st.is_dir_ && st.uid_ == (u32)cur_task->euid_)
        return true;
    return false;
}
int vfs__check_dac_read(const char *safe_path)
{
    if (!cur_task || !cur_task->is_ring3_)
        return 0;
    if (cur_task->euid_ == 0)
        return 0;
    if (vfs__strcasecmp(safe_path, "/System/Configuration/users.ini") == 0)
        return -err_acces;
    if (vfs__strncasecmp(safe_path, "/Users/", 7) == 0)
    {
        if (!is_users_home_owner(safe_path + 7))
            return -err_acces;
    }
    return 0;
}
int vfs__check_dac_write(const char *safe_path)
{
    if (!cur_task || !cur_task->is_ring3_)
        return 0;
    if (cur_task->euid_ == 0)
        return 0;
    if (vfs__strncasecmp(safe_path, "/System/IPC/asi.", 16) == 0 ||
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
    if (vfs__strncasecmp(safe_path, "/tmp/", 5) == 0 || vfs__strcasecmp(safe_path, "/tmp") == 0 ||
        vfs__strncasecmp(safe_path, "/temp/", 6) == 0 || vfs__strcasecmp(safe_path, "/temp") == 0)
        return 0;
    if (vfs__strncasecmp(safe_path, "/System/Drives/", 15) == 0)
        return 0;
    if (vfs__strncasecmp(safe_path, "/Users/", 7) == 0)
    {
        if (is_users_home_owner(safe_path + 7))
            return 0;
        return -err_acces;
    }
    return -err_acces;
}
int vfs__access(const char *path, int mode)
{
    if (!path)
        return -err_inval;
    struct stat st;
    int res = vfs__stat(path, &st);
    if (res != 0)
        return res;
    if (mode == 0)
        return 0;
    if (!cur_task || !cur_task->is_ring3_ || cur_task->euid_ == 0)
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
    if (cur_task->euid_ >= 0 && (u32)cur_task->euid_ == st.uid_)
        return (((st.mode_ >> 6) & req) == req) ? 0 : -err_acces;
    if (cur_task->egid_ == (int)st.gid_ || cur_task->gid_ == (int)st.gid_)
        return (((st.mode_ >> 3) & req) == req) ? 0 : -err_acces;
    for (int gi = 0; gi < cur_task->ngroups_ && gi < 16; gi++)
    {
        if (cur_task->groups_[gi] == st.gid_)
            return (((st.mode_ >> 3) & req) == req) ? 0 : -err_acces;
    }
    return ((st.mode_ & req) == req) ? 0 : -err_acces;
}

// end