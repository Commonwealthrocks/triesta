// elf_security.c
// last updated: 17/11/2026
#include "elf_internal.h"
#include "fs/path_handler.h"
#include "mm/heap.h"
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
    const char *bad[] =
        {
            "IFS=", "ENV=", "BASH_ENV=", "TMPDIR=", "GCONV_PATH=",
            "LOCPATH=", "NLSPATH=", "HOSTALIASES=", "RES_OPTIONS=", 0};
    for (int i = 0; bad[i]; i++)
    {
        if (is_elf_prefix(kv, bad[i]))
            return true;
    }
    return false;
}
static bool is_elf_case_prefix(const char *s, const char *prefix);

static bool is_elf_nosuid_path(const char *safe_exec_path)
{
    const char *rel = 0;
    struct vfs_mount *mnt = vfs__resolve_mount(safe_exec_path, &rel);
    return (mnt && (mnt->flags_ & MNT_NOSUID)) ||
           is_elf_case_prefix(safe_exec_path, "/tmp/") ||
           is_elf_case_prefix(safe_exec_path, "/temp/");
}
static bool can_elf_honor_setuid(const struct task *cred, const char *safe_exec_path, const struct stat *st)
{
    // sandboxed tasks must not escalate privileges on exec
    if (cred && (cred->is_pledge_active_ || cred->is_unveil_active_))
        return false;
    if (!st || !(st->mode_ & 04000U))
        return false;
    if (st->mode_ & 022U)
        return false;
    if (is_elf_nosuid_path(safe_exec_path))
        return false;
    return true;
}
void elf__check_setuid(const char *path, const struct task *cred, int *out_euid, int *out_suid, bool *out_secure)
{
    int uid = cred ? cred->uid_ : 0;
    int euid = cred ? cred->euid_ : 0;
    int suid = cred ? cred->suid_ : 0;
    char safe_exec_path[256];
    const char *cur_cwd = vfs__fetch_cur_cwd();
    path__norm_full(path, (cur_cwd && cur_cwd[0]) ? cur_cwd : "/", safe_exec_path, (int)sizeof(safe_exec_path));
    struct stat st;
    if (vfs__stat(safe_exec_path, &st) == 0 &&
        can_elf_honor_setuid(cred, safe_exec_path, &st))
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
static bool is_elf_case_prefix(const char *s, const char *prefix)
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
static bool is_elf_case_eq(const char *a, const char *b)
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
static bool is_elf_trusted_sys_bin(const char *safe_exec_path)
{
    if (!safe_exec_path || safe_exec_path[0] != '/')
        return false;
    bool in_trusted_dir =
        is_elf_case_prefix(safe_exec_path, "/system/commands/") ||
        is_elf_case_prefix(safe_exec_path, "/system/server/") ||
        is_elf_case_prefix(safe_exec_path, "/system/posix/") ||
        is_elf_case_eq(safe_exec_path, "/system/shell.elf") ||
        is_elf_case_eq(safe_exec_path, "/system/init.elf") ||
        is_elf_case_eq(safe_exec_path, "/system/asi.elf");
    if (!in_trusted_dir)
        return false;
    struct stat bst;
    if (vfs__stat(safe_exec_path, &bst) != 0)
        return false;
    if (bst.is_dir_)
        return false;
    if (bst.uid_ != 0)
        return false;
    if ((bst.mode_ & 022U) != 0)
        return false;
    return true;
}
void elf__apply_setuid_and_posix(struct task *t, struct task *cred_src, const char *path)
{
    if (cred_src && t != cred_src)
    {
        t->uid_ = cred_src->uid_;
        t->gid_ = cred_src->gid_;
        t->egid_ = cred_src->egid_;
        t->sgid_ = cred_src->sgid_;
        t->euid_ = cred_src->euid_;
        t->suid_ = (cred_src->euid_ == 0) ? cred_src->suid_ : cred_src->euid_;
        t->sid_ = cred_src->sid_;
        t->pgid_ = cred_src->pgid_;
        t->ngroups_ = cred_src->ngroups_;
        for (int gi = 0; gi < 16; gi++)
            t->groups_[gi] = cred_src->groups_[gi];
        strncpy(t->root_dir_, cred_src->root_dir_, 255);
        t->root_dir_[255] = '\0';
        strncpy(t->username_, cred_src->username_, 31);
        t->username_[31] = '\0';
        t->umask_ = cred_src->umask_;
        t->is_pledge_active_ = cred_src->is_pledge_active_;
        t->pledge_flags_ = cred_src->pledge_flags_;
        t->is_unveil_active_ = cred_src->is_unveil_active_;
        t->is_unveil_locked_ = cred_src->is_unveil_locked_;
        t->unveil_count_ = cred_src->unveil_count_;
        if (cred_src->unveil_paths_)
        {
            if (!t->unveil_paths_)
                t->unveil_paths_ = (char (*)[256])malloc_kern(16 * 256);
            if (t->unveil_paths_)
            {
                for (int i = 0; i < 16; i++)
                {
                    strncpy(t->unveil_paths_[i], cred_src->unveil_paths_[i], 255);
                    t->unveil_paths_[i][255] = '\0';
                    t->unveil_perms_[i] = cred_src->unveil_perms_[i];
                }
            }
        }
        else
        {
            for (int i = 0; i < 16; i++)
                t->unveil_perms_[i] = cred_src->unveil_perms_[i];
        }
    }
    char safe_exec_path[256];
    const char *cur_cwd = vfs__fetch_cur_cwd();
    path__norm_full(path, (cur_cwd && cur_cwd[0]) ? cur_cwd : "/", safe_exec_path, (int)sizeof(safe_exec_path));
    const char *base_bin = safe_exec_path;
    for (int i = 0; safe_exec_path[i]; i++)
    {
        if ((safe_exec_path[i] == '/' || safe_exec_path[i] == '\\') &&
            safe_exec_path[i + 1] != '\0')
        {
            base_bin = &safe_exec_path[i + 1];
        }
    }
    struct stat st;
    if (vfs__stat(safe_exec_path, &st) == 0 &&
        can_elf_honor_setuid(t, safe_exec_path, &st))
    {
        t->euid_ = (int)st.uid_;
        t->suid_ = (int)st.uid_;
    }
    else
    {
        t->suid_ = t->euid_;
        t->sgid_ = t->egid_;
    }
    if (t->pid_ == 1)
    {
        t->uid_ = 0;
        t->gid_ = 0;
        t->egid_ = 0;
        t->sgid_ = 0;
        t->euid_ = 0;
        t->suid_ = 0;
        t->sid_ = 1;
        t->pgid_ = 1;
        strcpy(t->username_, "root");
        strcpy(t->cwd_, "/");
        t->umask_ = 022U;
    }
    if (t->euid_ == 0)
    {
        t->is_posix_allowed_ = 1;
        return;
    }
    // cache trusted posix.ini across unprivileged spawns
    static char posix_ini_cache__[4096];
    static int posix_ini_len__ = -1;
    static u32 posix_ini_mtime__ = 0;
    static u32 posix_ini_size__ = 0;
    static smp_spinlock_t posix_cache_lock__ = SMP_SPINLOCK_INIT;
    char local_ini[4096];
    int local_len = 0;
    struct stat ini_st;
    bool is_ini_trusted = (vfs__stat("/System/Configuration/posix.ini", &ini_st) == 0 && !ini_st.is_dir_ && ini_st.uid_ == 0 && (ini_st.mode_ & 022U) == 0);
    if (is_ini_trusted)
    {
        irq_flags_t pflags;
        spin_lock_irqsave(&posix_cache_lock__, &pflags);
        bool is_hit = (posix_ini_len__ >= 0 && posix_ini_mtime__ == ini_st.mtime_ && posix_ini_size__ == ini_st.size_);
        if (is_hit && posix_ini_len__ > 0)
        {
            local_len = posix_ini_len__ < (int)sizeof(local_ini) - 1 ? posix_ini_len__ : (int)sizeof(local_ini) - 1;
            memcpy(local_ini, posix_ini_cache__, (usize)local_len);
            local_ini[local_len] = '\0';
        }
        spin_unlock_irqrestore(&posix_cache_lock__, pflags);
        if (!is_hit)
        {
            int fd_ini = vfs__open("/System/Configuration/posix.ini", 0);
            if (fd_ini >= 0)
            {
                int n = vfs__read(fd_ini, (u8 *)local_ini, (int)sizeof(local_ini) - 1);
                vfs__close(fd_ini);
                spin_lock_irqsave(&posix_cache_lock__, &pflags);
                posix_ini_mtime__ = ini_st.mtime_;
                posix_ini_size__ = ini_st.size_;
                if (n > 0)
                {
                    local_len = n;
                    local_ini[local_len] = '\0';
                    memcpy(posix_ini_cache__, local_ini, (usize)local_len + 1U);
                    posix_ini_len__ = local_len;
                }
                else
                {
                    posix_ini_len__ = 0;
                }
                spin_unlock_irqrestore(&posix_cache_lock__, pflags);
            }
        }
    }
    bool is_allowed = false;
    if (is_ini_trusted && local_len > 0 && strstr(local_ini, "allow_unprivileged=1") != 0)
        is_allowed = true;
    if (!is_allowed && is_elf_trusted_sys_bin(safe_exec_path))
    {
        char *oz = (local_len > 0) ? strstr(local_ini, "[omission_zone]") : 0;
        if (oz)
        {
            char *tools = strstr(oz, "tools=");
            if (tools)
            {
                tools += 6;
                char *p = tools;
                while (*p && *p != '\r' && *p != '\n')
                {
                    while (*p == ',' || *p == ' ' || *p == '\t')
                        p++;
                    if (!*p || *p == '\r' || *p == '\n')
                        break;
                    char *tok_start = p;
                    while (*p && *p != ',' && *p != ' ' && *p != '\t' &&
                           *p != '\r' && *p != '\n')
                        p++;
                    char save = *p;
                    *p = '\0';
                    if ((tok_start[0] == '/' && is_elf_case_eq(tok_start, safe_exec_path)) ||
                        (tok_start[0] != '/' && strcmp(tok_start, base_bin) == 0))
                    {
                        is_allowed = true;
                        *p = save;
                        break;
                    }
                    *p = save;
                }
            }
        }
        if (!is_allowed)
        {
            const char *default_omitted[] =
                {
                    "shell.elf", "sh", "whoami.elf", "grep.elf", "cat.elf",
                    "edit.elf", "ls.elf", "which.elf", "echo.elf",
                    "head.elf", "tail.elf", "wc.elf", 0};
            for (int k = 0; default_omitted[k]; k++)
            {
                if (strcmp(base_bin, default_omitted[k]) == 0)
                {
                    is_allowed = true;
                    break;
                }
            }
        }
    }
    t->is_posix_allowed_ = is_allowed ? 1 : 0;
}

// end