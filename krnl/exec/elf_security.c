// elf_security.c
// last updated: 06/12/2026
#include "elf_internal.h"
#include "dlib/string.h"
static bool is_elf_prefix(const char *s, const char *prefix)
{
    while (*prefix)
    {
        if (*s++ != *prefix++)
            return false;
    }
    return true;
}
bool is_elf_unsafe_env(const char *kv)
{
    if (!kv)
        return true;
    if (is_elf_prefix(kv, "LD_"))
        return true;
    const char *bad[] = {
        "IFS=", "ENV=", "BASH_ENV=", "TMPDIR=", "GCONV_PATH=",
        "LOCPATH=", "NLSPATH=", "HOSTALIASES=", "RES_OPTIONS=", 0};
    for (int i = 0; bad[i]; i++)
    {
        if (is_elf_prefix(kv, bad[i]))
            return true;
    }
    return false;
}
bool is_elf_case_prefix(const char *s, const char *prefix)
{
    if (!s || !prefix)
        return false;
    while (*prefix)
    {
        char a = *s++;
        char b = *prefix++;
        if (a >= 'A' && a <= 'Z')
            a += 32;
        if (b >= 'A' && b <= 'Z')
            b += 32;
        if (a != b)
            return false;
    }
    return true;
}
bool is_elf_case_eq(const char *a, const char *b)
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
static bool is_elf_nosuid_path(const char *safe_exec_path)
{
    const char *rel = 0;
    struct vfs_mount *mnt = vfs__resolve_mount_ref(safe_exec_path, &rel);
    bool is_ns = false;
    if (mnt)
    {
        is_ns = (mnt->flags_ & MNT_NOSUID) != 0;
        vfs__mount_dec_ref(mnt);
    }
    return is_ns || is_elf_case_prefix(safe_exec_path, "/tmp/") || is_elf_case_prefix(safe_exec_path, "/temp/");
}
bool can_elf_honor_setuid(const struct task *cred, const char *safe_exec_path, const struct stat *st)
{
    // sandboxed or chrooted tasks must not escalate privileges on exec
    if (cred && (cred->is_pledge_active_ || cred->is_unveil_active_ || (cred->root_dir_[0] == '/' && cred->root_dir_[1] != '\0')))
        return false;
    if (!st || !(st->mode_ & 04000U))
        return false;
    if (st->mode_ & 022U)
        return false;
    if (!safe_exec_path || safe_exec_path[0] != '/' || is_elf_nosuid_path(safe_exec_path))
        return false;
    return true;
}
void elf__check_setuid_stat(const char *path, const struct stat *st_opt, bool has_stat, const struct task *cred, int *out_euid, int *out_suid, bool *out_secure)
{
    int uid = cred ? cred->uid_ : 0;
    int euid = cred ? cred->euid_ : 0;
    int suid = cred ? cred->suid_ : 0;
    char safe_exec_path[256];
    bool is_canon_ok = (path && vfs__resolve_canon(path, true, safe_exec_path, (int)sizeof(safe_exec_path)) == 0);
    struct stat st;
    bool is_ok_stat = false;
    if (is_canon_ok)
    {
        if (has_stat && st_opt)
        {
            st = *st_opt;
            is_ok_stat = true;
        }
        else if (!has_stat && vfs__stat(safe_exec_path, &st) == 0)
        {
            is_ok_stat = true;
        }
    }
    if (is_canon_ok && is_ok_stat && can_elf_honor_setuid(cred, safe_exec_path, &st))
    {
        euid = (int)st.uid_;
        suid = (int)st.uid_;
    }
    else if (cred)
    {
        suid = euid;
    }
    int cur_euid = cred ? cred->euid_ : 0;
    bool is_sec = (euid != uid || euid != cur_euid);
    if (out_euid)
        *out_euid = euid;
    if (out_suid)
        *out_suid = suid;
    if (out_secure)
        *out_secure = is_sec;
}
bool is_elf_root_safe_node(const char *path, bool is_want_dir, struct stat *out_st)
{
    struct stat st;
    if (!path || vfs__stat(path, &st) != 0)
        return false;
    if (is_want_dir && !st.is_dir_)
        return false;
    if (!is_want_dir && st.is_dir_)
        return false;
    if (st.uid_ != 0 || (st.mode_ & 022U) != 0)
        return false;
    if (out_st)
        *out_st = st;
    return true;
}
bool is_elf_ancestors_trusted(const char *safe_path)
{
    if (!safe_path || safe_path[0] != '/')
        return false;
    if (!is_elf_root_safe_node("/", true, 0))
        return false;
    char anc[256];
    int len = 0;
    anc[len++] = '/';
    for (int i = 1; safe_path[i] && len < (int)sizeof(anc) - 1; i++)
    {
        if (safe_path[i] == '/')
        {
            anc[len] = '\0';
            if (len > 1 && !is_elf_root_safe_node(anc, true, 0))
                return false;
        }
        anc[len++] = safe_path[i];
    }
    return true;
}
bool is_elf_trusted_sys_bin(const char *safe_exec_path, struct stat *out_st)
{
    if (!safe_exec_path || safe_exec_path[0] != '/')
        return false;
    if (cur_task && cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
        return false;
    bool is_in_trusted_dir =
        is_elf_case_prefix(safe_exec_path, "/system/commands/") ||
        is_elf_case_prefix(safe_exec_path, "/system/server/") ||
        is_elf_case_prefix(safe_exec_path, "/system/posix/") ||
        is_elf_case_prefix(safe_exec_path, "/system/libraries/gcc/") ||
        is_elf_case_prefix(safe_exec_path, "/system/libraries/gnu_binutils/") ||
        is_elf_case_eq(safe_exec_path, "/system/shell.elf") ||
        is_elf_case_eq(safe_exec_path, "/system/init.elf") ||
        is_elf_case_eq(safe_exec_path, "/system/asi.elf");
    if (!is_in_trusted_dir)
        return false;
    if (!is_elf_ancestors_trusted(safe_exec_path))
        return false;
    struct stat lst;
    if (vfs__lstat(safe_exec_path, &lst) != 0 || (lst.mode_ & 0xF000U) == 0xA000U)
        return false;
    return is_elf_root_safe_node(safe_exec_path, false, out_st);
}

// end