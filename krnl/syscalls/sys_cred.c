// sys_cred.c
// last updated: 26/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "core/lock.h"
#include "core/task.h"
#include "fs/vfs.h"
#include "fs/path_handler.h"
#include "security/sandbox.h"
#include "dlib/string.h"
extern struct task *task_queue__;
extern smp_spinlock_t global_task_lock__;
extern void elf__refresh_posix_perm(struct task *t);
static int grp_uid_username(int target_uid, char *out_buf, int out_sz)
{
    if (!out_buf || out_sz <= 1 || target_uid < 0)
        return -err_inval;
    struct vfs_node *node = vfs__open_node_detached("/System/Configuration/users.ini", 0);
    if (!node || !node->read_)
    {
        if (node)
            vfs__rel_node(node);
        return -err_noent;
    }
    char section[32];
    section[0] = '\0';
    char line[160];
    int lpos = 0;
    u64 off = 0;
    u8 chunk[256];
    bool is_found = false;
    while (!is_found && off < 16384)
    {
        int r = node->read_(node, off, (u32)sizeof(chunk), chunk);
        if (r <= 0)
            break;
        off += (u64)r;
        for (int i = 0; i < r && !is_found; i++)
        {
            char c = (char)chunk[i];
            if (c == '\r')
                continue;
            if (c != '\n')
            {
                if (lpos < (int)sizeof(line) - 1)
                    line[lpos++] = c;
                continue;
            }
            line[lpos] = '\0';
            lpos = 0;
            char *p = line;
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p == '[')
            {
                p++;
                int si = 0;
                while (*p && *p != ']' && si < (int)sizeof(section) - 1)
                    section[si++] = *p++;
                section[si] = '\0';
            }
            else if (section[0] && p[0] == 'u' && p[1] == 'i' && p[2] == 'd' && p[3] == '=')
            {
                int val = 0;
                const char *d = p + 4;
                if (*d >= '0' && *d <= '9')
                {
                    while (*d >= '0' && *d <= '9')
                    {
                        val = val * 10 + (*d - '0');
                        d++;
                    }
                    if (val == target_uid)
                    {
                        strncpy(out_buf, section, (usize)(out_sz - 1));
                        out_buf[out_sz - 1] = '\0';
                        is_found = true;
                    }
                }
            }
        }
    }
    vfs__rel_node(node);
    return is_found ? 0 : -err_noent;
}
void cred__apply_euid_name(struct task *task, int new_euid, const char *explicit_name)
{
    if (!task)
        return;
    if (explicit_name && explicit_name[0])
    {
        strncpy(task->username_, explicit_name, 31);
        task->username_[31] = '\0';
        return;
    }
    if (new_euid == 0)
    {
        strncpy(task->username_, "root", 31);
        task->username_[31] = '\0';
        return;
    }
    char resolved[32];
    if (grp_uid_username(new_euid, resolved, (int)sizeof(resolved)) == 0)
    {
        strncpy(task->username_, resolved, 31);
        task->username_[31] = '\0';
    }
    else if (strcmp(task->username_, "root") == 0 || !task->username_[0])
    {
        strncpy(task->username_, "user", 31);
        task->username_[31] = '\0';
    }
}
u64 sys_getuid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return cur_task ? (u64)cur_task->uid_ : 0;
}
u64 sys_geteuid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return cur_task ? (u64)cur_task->euid_ : 0;
}
u64 sys_setuid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (!cur_task)
        return (u64)-err_perm;
    if ((i64)arg1 < 0 || (i64)arg1 > 0x7FFFFFFFLL)
        return (u64)-err_inval;
    int new_uid = (int)arg1;
    if (cur_task->euid_ != 0)
    {
        if (new_uid == cur_task->uid_ || new_uid == cur_task->suid_)
        {
            cred__apply_euid_name(cur_task, new_uid, 0);
            cur_task->euid_ = new_uid;
            elf__refresh_posix_perm(cur_task);
            task__sync_tgid_creds(cur_task);
            return 0;
        }
        return (u64)-err_perm;
    }
    char kname[32];
    kname[0] = '\0';
    // only accept explicit username from setuser() with magic arg3
    if (arg2 != 0 && arg3 == 0x55534552ULL)
    {
        if (uaccess__str_from_user(kname, (const char *)arg2, sizeof(kname)) < 0)
            kname[0] = '\0';
        kname[31] = '\0';
    }
    cred__apply_euid_name(cur_task, new_uid, kname[0] ? kname : 0);
    cur_task->uid_ = new_uid;
    cur_task->euid_ = new_uid;
    cur_task->suid_ = new_uid;
    elf__refresh_posix_perm(cur_task);
    task__sync_tgid_creds(cur_task);
    return 0;
}
u64 sys_getuser_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char *user_buf = (char *)arg1;
    u64 max_len = arg2;
    if (!cur_task || !user_buf || max_len == 0)
        return (u64)-err_inval;
    const char *name = cur_task->username_[0] ? cur_task->username_ : (cur_task->uid_ == 0 ? "root" : "user");
    u64 nlen = (u64)strlen(name);
    if (nlen >= max_len)
        nlen = max_len - 1;
    char kbuf[33];
    if (nlen > 32)
        nlen = 32;
    memcpy(kbuf, name, nlen);
    kbuf[nlen] = '\0';
    if (uaccess__to_user(user_buf, kbuf, nlen + 1) != 0)
        return (u64)-err_fault;
    return nlen;
}
u64 sys_getgid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return cur_task ? (u64)cur_task->gid_ : 0;
}
u64 sys_getegid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return cur_task ? (u64)cur_task->egid_ : 0;
}
u64 sys_setgid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task)
        return (u64)-err_perm;
    if ((i64)arg1 < 0 || (i64)arg1 > 0x7FFFFFFFLL)
        return (u64)-err_inval;
    int new_gid = (int)arg1;
    if (cur_task->euid_ == 0)
    {
        cur_task->gid_ = new_gid;
        cur_task->egid_ = new_gid;
        cur_task->sgid_ = new_gid;
        task__sync_tgid_creds(cur_task);
        return 0;
    }
    if (new_gid == cur_task->gid_ || new_gid == cur_task->sgid_)
    {
        cur_task->egid_ = new_gid;
        task__sync_tgid_creds(cur_task);
        return 0;
    }
    return (u64)-err_perm;
}
u64 sys_setresuid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (!cur_task)
        return (u64)-err_perm;
    if ((i64)arg1 < -1 || (i64)arg1 > 0x7FFFFFFFLL || (i64)arg2 < -1 || (i64)arg2 > 0x7FFFFFFFLL || (i64)arg3 < -1 || (i64)arg3 > 0x7FFFFFFFLL)
        return (u64)-err_inval;
    int ruid = (int)arg1;
    int euid = (int)arg2;
    int suid = (int)arg3;
    if (cur_task->euid_ != 0)
    {
        if (ruid != -1 && ruid != cur_task->uid_ &&
            ruid != cur_task->euid_ && ruid != cur_task->suid_)
            return (u64)-err_perm;
        if (euid != -1 && euid != cur_task->uid_ &&
            euid != cur_task->euid_ && euid != cur_task->suid_)
            return (u64)-err_perm;
        if (suid != -1 && suid != cur_task->uid_ &&
            suid != cur_task->euid_ && suid != cur_task->suid_)
            return (u64)-err_perm;
    }
    if (ruid != -1)
        cur_task->uid_ = ruid;
    if (euid != -1)
    {
        cred__apply_euid_name(cur_task, euid, 0);
        cur_task->euid_ = euid;
    }
    if (suid != -1)
        cur_task->suid_ = suid;
    elf__refresh_posix_perm(cur_task);
    task__sync_tgid_creds(cur_task);
    return 0;
}
u64 sys_setresgid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (!cur_task)
        return (u64)-err_perm;
    if ((i64)arg1 < -1 || (i64)arg1 > 0x7FFFFFFFLL || (i64)arg2 < -1 || (i64)arg2 > 0x7FFFFFFFLL || (i64)arg3 < -1 || (i64)arg3 > 0x7FFFFFFFLL)
        return (u64)-err_inval;
    int rgid = (int)arg1;
    int egid = (int)arg2;
    int sgid = (int)arg3;
    if (cur_task->euid_ != 0)
    {
        if (rgid != -1 && rgid != cur_task->gid_ &&
            rgid != cur_task->egid_ && rgid != cur_task->sgid_)
            return (u64)-err_perm;
        if (egid != -1 && egid != cur_task->gid_ &&
            egid != cur_task->egid_ && egid != cur_task->sgid_)
            return (u64)-err_perm;
        if (sgid != -1 && sgid != cur_task->gid_ &&
            sgid != cur_task->egid_ && sgid != cur_task->sgid_)
            return (u64)-err_perm;
    }
    if (rgid != -1)
        cur_task->gid_ = rgid;
    if (egid != -1)
        cur_task->egid_ = egid;
    if (sgid != -1)
        cur_task->sgid_ = sgid;
    task__sync_tgid_creds(cur_task);
    return 0;
}
u64 sys_getgroups_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (!cur_task)
        return (u64)-err_perm;
    if (arg1 > 0x7FFFFFFFULL)
        return (u64)-err_inval;
    int size = (int)arg1;
    u32 *list = (u32 *)arg2;
    if (size < 0)
        return (u64)-err_inval;
    int n = cur_task->ngroups_;
    if (n < 0)
        n = 0;
    if (n > TASK_MAX_GROUPS)
        n = TASK_MAX_GROUPS;
    if (size == 0)
        return (u64)n;
    if (size < n)
        return (u64)-err_inval;
    if (n > 0)
    {
        if (!list || uaccess__to_user(list, cur_task->groups_, (u64)n * sizeof(u32)) != 0)
            return (u64)-err_fault;
    }
    return (u64)n;
}
u64 sys_setgroups_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (!cur_task || cur_task->euid_ != 0)
        return (u64)-err_perm;
    u64 size = arg1;
    const u32 *list = (const u32 *)arg2;
    if (size > (u64)TASK_MAX_GROUPS)
        return (u64)-err_inval;
    u32 kgroups[TASK_MAX_GROUPS];
    for (int i = 0; i < TASK_MAX_GROUPS; i++)
        kgroups[i] = 0;
    if (size > 0)
    {
        if (!list || uaccess__from_user(kgroups, list, size * sizeof(u32)) != 0)
            return (u64)-err_fault;
    }
    cur_task->ngroups_ = (int)size;
    for (int i = 0; i < TASK_MAX_GROUPS; i++)
        cur_task->groups_[i] = kgroups[i];
    task__sync_tgid_creds(cur_task);
    return 0;
}
u64 sys_setsid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    if (!cur_task)
        return (u64)-err_perm;
    int cur_tgid = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    bool is_pgid_used = (cur_task->pgid_ == cur_tgid);
    if (!is_pgid_used && task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->state_ != _task_dead && curr->pgid_ == cur_tgid)
            {
                is_pgid_used = true;
                break;
            }
            curr = curr->global_next_;
        } while (curr != task_queue__);
    }
    if (is_pgid_used)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return (u64)-err_perm;
    }
    cur_task->sid_ = cur_tgid;
    cur_task->pgid_ = cur_tgid;
    cur_task->ctty_pty_id_ = -1;
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return (u64)cur_tgid;
}
u64 sys_getpgrp_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return cur_task ? (u64)cur_task->pgid_ : 0;
}
u64 sys_setpgid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (!cur_task)
        return (u64)-err_perm;
    if (arg1 > 0x7FFFFFFFULL || arg2 > 0x7FFFFFFFULL)
        return (u64)-err_inval;
    int pid = (int)arg1;
    int pgid = (int)arg2;
    int cur_tgid = cur_task->tgid_ ? cur_task->tgid_ : cur_task->pid_;
    if (pid == 0)
        pid = cur_tgid;
    if (pgid < 0)
        return (u64)-err_inval;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    struct task *target = 0;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->pid_ == pid)
            {
                target = curr;
                break;
            }
            curr = curr->global_next_;
        } while (curr != task_queue__);
    }
    if (!target)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return (u64)-err_srch;
    }
    if (target != cur_task && target->ppid_ != cur_tgid)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return (u64)-err_perm;
    }
    if (target->sid_ != cur_task->sid_ || target->sid_ == target->pid_)
    {
        spin_unlock_irqrestore(&global_task_lock__, flags);
        return (u64)-err_perm;
    }
    if (pgid == 0)
        pgid = target->pid_;
    if (pgid != target->pid_)
    {
        bool is_pgrp_in_sid = false;
        if (task_queue__)
        {
            struct task *curr = task_queue__;
            do
            {
                if (curr->pgid_ == pgid && curr->sid_ == cur_task->sid_)
                {
                    is_pgrp_in_sid = true;
                    break;
                }
                curr = curr->global_next_;
            } while (curr != task_queue__);
        }
        if (!is_pgrp_in_sid)
        {
            spin_unlock_irqrestore(&global_task_lock__, flags);
            return (u64)-err_perm;
        }
    }
    target->pgid_ = pgid;
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return 0;
}
u64 sys_getpgid_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task)
        return (u64)-err_perm;
    int pid = (int)arg1;
    if (pid == 0 || pid == cur_task->pid_)
        return (u64)cur_task->pgid_;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    int res = -err_srch;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->pid_ == pid)
            {
                res = curr->pgid_;
                break;
            }
            curr = curr->global_next_;
        } while (curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
    return (u64)res;
}
u64 sys_chroot_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task || cur_task->euid_ != 0)
        return (u64)-err_perm;
    char kpath[256];
    isize slen = uaccess__str_from_user(kpath, (const char *)arg1, sizeof(kpath));
    if (slen < 0)
        return (u64)slen;
    int uerr = -err_acces;
    if (!is_unveil_canon_ok(cur_task, kpath, true, UNVEIL_READ, &uerr))
        return (u64)uerr;
    char new_root[256];
    int cres = vfs__resolve_canon(kpath, true, new_root, (int)sizeof(new_root));
    if (cres != 0)
        return (u64)cres;
    struct stat st;
    int sres = vfs__stat_abs(new_root, &st);
    if (sres != 0)
        return (u64)sres;
    if (!st.is_dir_)
        return (u64)-err_notdir;
    strncpy(cur_task->root_dir_, new_root, 255);
    cur_task->root_dir_[255] = '\0';
    strcpy(cur_task->cwd_, "/");
    task__sync_tgid_fs(cur_task);
    return 0;
}

// end