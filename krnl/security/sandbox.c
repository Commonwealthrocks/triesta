// sandbox.c
// last updated: 26/12/2026
#include "sandbox.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "core/serial.h"
#include "dlib/string.h"
#include "drivers/terminal.h"
#include "fs/vfs.h"
#include "mm/heap.h"
#include "posix/errno.h"
#include "posix/termios.h"
extern int path__norm_full(const char *in_path, const char *cwd, char *out_path, int out_sz);
static bool is_tok_case_eq(const char *a, const char *b)
{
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
u32 sandbox__expand_legacy_mask(u32 mask)
{
    if (mask & PLEDGE_STDIO)
        mask |= PLEDGE_TTY;
    if (mask & PLEDGE_PROC)
        mask |= PLEDGE_EXEC;
    if (mask & PLEDGE_CONFIG)
        mask |= PLEDGE_FATTR | PLEDGE_ID;
    return mask;
}
int sandbox__parse_pledge_tokens(const char *promises, bool is_ini_mode, u32 *out_flags)
{
    if (!promises || !out_flags)
        return -err_inval;
    u32 flags = 0;
    char buf[256];
    strncpy(buf, promises, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char *tok = buf;
    while (*tok)
    {
        while (*tok == ' ' || *tok == '\t' || *tok == ',')
            tok++;
        if (!*tok)
            break;
        char *nxt = tok;
        while (*nxt && *nxt != ' ' && *nxt != '\t' && *nxt != ',')
            nxt++;
        char save = *nxt;
        *nxt = '\0';
        if (is_tok_case_eq(tok, "stdio"))
            flags |= is_ini_mode ? (PLEDGE_STDIO | PLEDGE_TTY) : PLEDGE_STDIO;
        else if (is_tok_case_eq(tok, "rpath") || is_tok_case_eq(tok, "getpw") ||
                 is_tok_case_eq(tok, "ps") || is_tok_case_eq(tok, "vminfo"))
            flags |= PLEDGE_RPATH;
        else if (is_tok_case_eq(tok, "wpath"))
            flags |= PLEDGE_WPATH;
        else if (is_tok_case_eq(tok, "cpath"))
            flags |= PLEDGE_CPATH;
        else if (is_tok_case_eq(tok, "tmppath"))
            flags |= PLEDGE_RPATH | PLEDGE_WPATH | PLEDGE_CPATH;
        else if (is_tok_case_eq(tok, "dpath"))
            flags |= PLEDGE_CPATH | PLEDGE_CONFIG;
        else if (is_tok_case_eq(tok, "inet") || is_tok_case_eq(tok, "dns"))
            flags |= PLEDGE_INET;
        else if (is_tok_case_eq(tok, "unix") || is_tok_case_eq(tok, "recvfd") ||
                 is_tok_case_eq(tok, "sendfd"))
            flags |= PLEDGE_UNIX;
        else if (is_tok_case_eq(tok, "proc"))
            flags |= is_ini_mode ? (PLEDGE_PROC | PLEDGE_EXEC) : PLEDGE_PROC;
        else if (is_tok_case_eq(tok, "exec"))
            flags |= PLEDGE_EXEC;
        else if (is_tok_case_eq(tok, "fattr") || is_tok_case_eq(tok, "chown"))
            flags |= PLEDGE_FATTR;
        else if (is_tok_case_eq(tok, "tty"))
            flags |= PLEDGE_TTY;
        else if (is_tok_case_eq(tok, "id"))
            flags |= PLEDGE_ID;
        else if (is_tok_case_eq(tok, "config") || is_tok_case_eq(tok, "settime"))
            flags |= PLEDGE_CONFIG | PLEDGE_FATTR | PLEDGE_ID;
        else if (is_tok_case_eq(tok, "flock") || is_tok_case_eq(tok, "prot_exec"))
            flags |= PLEDGE_STDIO;
        else if (is_tok_case_eq(tok, "error"))
            flags |= PLEDGE_ERROR;
        else
            return -err_inval;
        if (save)
            *nxt = save;
        tok = nxt;
    }
    *out_flags = flags;
    return 0;
}
static int sandbox__norm_path(const char *src, const char *cwd, char *out_dst, int max_len)
{
    if (!cwd || !cwd[0])
        cwd = "/";
    return vfs__norm_task_path(src, cwd, out_dst, max_len);
}
static void sandbox__abort_pledge(struct task *task, u64 sys_num)
{
    if (task && (task->pledge_flags_ & PLEDGE_ERROR))
        return;
    serial__puts("\nsecurity: disallowed pledge API '");
    serial__puts(task->cmdline_);
    serial__puts("' (PID ");
    serial__put_dec(task->pid_);
    serial__puts(") unpledged syscall #");
    serial__put_dec(sys_num);
    serial__puts("\n");
    task__send_sig(task, 9);
}
static bool is_path_case_eq(const char *a, const char *b)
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
static bool is_path_prefix(const char *full, const char *prefix)
{
    if (!prefix || !prefix[0])
        return false;
    int i = 0;
    while (prefix[i])
    {
        char c1 = full[i];
        char c2 = prefix[i];
        if (c1 >= 'A' && c1 <= 'Z')
            c1 += 32;
        if (c2 >= 'A' && c2 <= 'Z')
            c2 += 32;
        if (c1 != c2)
            return false;
        i++;
    }
    return full[i] == '\0' || full[i] == '/' || (i > 0 && prefix[i - 1] == '/');
}
u64 sys_pledge_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    const char *user_promises = (const char *)arg1;
    const char *user_exec = (const char *)arg2;
    if (!user_promises && !user_exec)
        return 0;
    extern struct task *cur_task;
    if (!cur_task)
        return (u64)-err_perm;
    u32 new_flags = 0;
    if (user_promises)
    {
        char promises[512];
        if (uaccess__str_from_user(promises, user_promises, sizeof(promises)) < 0)
            return (u64)-err_fault;
        int rc = sandbox__parse_pledge_tokens(promises, false, &new_flags);
        if (rc != 0)
            return (u64)rc;
    }
    u32 new_exec = 0;
    if (user_exec)
    {
        char exec_buf[512];
        if (uaccess__str_from_user(exec_buf, user_exec, sizeof(exec_buf)) < 0)
            return (u64)-err_fault;
        int rc = sandbox__parse_pledge_tokens(exec_buf, false, &new_exec);
        if (rc != 0)
            return (u64)rc;
    }
    if (user_promises)
    {
        if (!cur_task->is_pledge_active_)
        {
            cur_task->is_pledge_active_ = true;
            cur_task->pledge_flags_ = new_flags;
        }
        else
        {
            cur_task->pledge_flags_ &= new_flags;
        }
        if (cur_task->has_exec_pledge_)
            cur_task->exec_pledge_flags_ &= cur_task->pledge_flags_;
    }
    if (user_exec)
    {
        if (!cur_task->has_exec_pledge_)
        {
            cur_task->has_exec_pledge_ = true;
            cur_task->exec_pledge_flags_ = cur_task->is_pledge_active_ ? (new_exec & cur_task->pledge_flags_) : new_exec;
        }
        else
        {
            cur_task->exec_pledge_flags_ &= new_exec;
            if (cur_task->is_pledge_active_)
                cur_task->exec_pledge_flags_ &= cur_task->pledge_flags_;
        }
    }
    task__sync_tgid_sandbox(cur_task);
    return 0;
}
void sandbox__free_unveil_paths(char **paths, int count)
{
    if (!paths)
        return;
    if (count > MAX_UNVEIL_PATHS)
        count = MAX_UNVEIL_PATHS;
    for (int i = 0; i < count; i++)
    {
        if (paths[i])
            mfree_kern(paths[i]);
    }
    mfree_kern(paths);
}
char **sandbox__clone_unveil_paths(char *const *src, int count)
{
    if (!src)
        return 0;
    if (count < 0)
        count = 0;
    if (count > MAX_UNVEIL_PATHS)
        count = MAX_UNVEIL_PATHS;
    char **dst = (char **)malloc_kern((usize)MAX_UNVEIL_PATHS * sizeof(char *));
    if (!dst)
        return 0;
    memset(dst, 0, (usize)MAX_UNVEIL_PATHS * sizeof(char *));
    for (int i = 0; i < count; i++)
    {
        if (!src[i])
            continue;
        usize len = strlen(src[i]);
        char *copy = (char *)malloc_kern(len + 1);
        if (!copy)
        {
            sandbox__free_unveil_paths(dst, i);
            return 0;
        }
        memcpy(copy, src[i], len + 1);
        dst[i] = copy;
    }
    return dst;
}
u64 sys_unveil_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    const char *path = (const char *)arg1;
    const char *perms_str = (const char *)arg2;
    extern struct task *cur_task;
    if (!cur_task)
        return (u64)-err_perm;
    if (!path && !perms_str)
    {
        if (cur_task->vm_)
        {
            irq_flags_t sf;
            spin_lock_irqsave(&cur_task->vm_->sandbox_lock__, &sf);
            cur_task->vm_->is_unveil_active_ = true;
            cur_task->vm_->is_unveil_locked_ = true;
            spin_unlock_irqrestore(&cur_task->vm_->sandbox_lock__, sf);
        }
        cur_task->is_unveil_active_ = true;
        cur_task->is_unveil_locked_ = true;
        task__sync_tgid_sandbox(cur_task);
        return 0;
    }
    if (cur_task->is_unveil_locked_ || !path || !perms_str)
        return (u64)-err_perm;
    char *kpath = vfs__path_alloc();
    char *norm = vfs__path_alloc();
    if (!kpath || !norm)
    {
        vfs__path_free(kpath);
        vfs__path_free(norm);
        return (u64)-err_nomem;
    }
    char kperms[16];
    isize r_path = uaccess__str_from_user(kpath, path, VFS_PATH_MAX);
    if (r_path < 0)
    {
        vfs__path_free(kpath);
        vfs__path_free(norm);
        return (u64)r_path;
    }
    isize r_perms = uaccess__str_from_user(kperms, perms_str, sizeof(kperms));
    if (r_perms < 0)
    {
        vfs__path_free(kpath);
        vfs__path_free(norm);
        return (u64)r_perms;
    }
    u32 perms = 0;
    for (int i = 0; kperms[i]; i++)
    {
        if (kperms[i] == 'r')
            perms |= UNVEIL_READ;
        else if (kperms[i] == 'w')
            perms |= UNVEIL_WRITE;
        else if (kperms[i] == 'x')
            perms |= UNVEIL_EXEC;
        else if (kperms[i] == 'c')
            perms |= UNVEIL_CREATE;
    }
    int nrc = sandbox__norm_path(kpath, cur_task->cwd_, norm, VFS_PATH_MAX);
    vfs__path_free(kpath);
    if (nrc < 0)
    {
        vfs__path_free(norm);
        return (u64)nrc;
    }
    usize nlen = strlen(norm);
    char *pdup = (char *)malloc_kern(nlen + 1);
    if (!pdup)
    {
        vfs__path_free(norm);
        return (u64)-err_nomem;
    }
    memcpy(pdup, norm, nlen + 1);
    vfs__path_free(norm);
    if (cur_task->vm_)
    {
        irq_flags_t sf;
        spin_lock_irqsave(&cur_task->vm_->sandbox_lock__, &sf);
        if (cur_task->vm_->is_unveil_locked_)
        {
            spin_unlock_irqrestore(&cur_task->vm_->sandbox_lock__, sf);
            mfree_kern(pdup);
            return (u64)-err_perm;
        }
        if (!cur_task->vm_->unveil_paths_)
        {
            char **new_paths = (char **)malloc_kern((usize)MAX_UNVEIL_PATHS * sizeof(char *));
            if (!new_paths)
            {
                spin_unlock_irqrestore(&cur_task->vm_->sandbox_lock__, sf);
                mfree_kern(pdup);
                return (u64)-err_nomem;
            }
            memset(new_paths, 0, (usize)MAX_UNVEIL_PATHS * sizeof(char *));
            cur_task->vm_->unveil_paths_ = new_paths;
        }
        for (int i = 0; i < cur_task->vm_->unveil_count_; i++)
        {
            if (cur_task->vm_->unveil_paths_[i] && is_path_case_eq(cur_task->vm_->unveil_paths_[i], pdup))
            {
                cur_task->vm_->unveil_perms_[i] &= perms;
                spin_unlock_irqrestore(&cur_task->vm_->sandbox_lock__, sf);
                mfree_kern(pdup);
                return 0;
            }
        }
        if (cur_task->vm_->unveil_count_ >= MAX_UNVEIL_PATHS)
        {
            spin_unlock_irqrestore(&cur_task->vm_->sandbox_lock__, sf);
            mfree_kern(pdup);
            return (u64)-err_perm;
        }
        cur_task->vm_->is_unveil_active_ = true;
        int idx = cur_task->vm_->unveil_count_++;
        cur_task->vm_->unveil_paths_[idx] = pdup;
        cur_task->vm_->unveil_perms_[idx] = perms;
        spin_unlock_irqrestore(&cur_task->vm_->sandbox_lock__, sf);
        cur_task->is_unveil_active_ = true;
        task__sync_tgid_sandbox(cur_task);
        return 0;
    }
    if (!cur_task->unveil_paths_)
    {
        cur_task->unveil_paths_ = (char **)malloc_kern((usize)MAX_UNVEIL_PATHS * sizeof(char *));
        if (!cur_task->unveil_paths_)
        {
            mfree_kern(pdup);
            return (u64)-err_nomem;
        }
        memset(cur_task->unveil_paths_, 0, (usize)MAX_UNVEIL_PATHS * sizeof(char *));
    }
    for (int i = 0; i < cur_task->unveil_count_; i++)
    {
        if (cur_task->unveil_paths_[i] && is_path_case_eq(cur_task->unveil_paths_[i], pdup))
        {
            cur_task->unveil_perms_[i] &= perms;
            mfree_kern(pdup);
            return 0;
        }
    }
    if (cur_task->unveil_count_ >= MAX_UNVEIL_PATHS)
    {
        mfree_kern(pdup);
        return (u64)-err_perm;
    }
    cur_task->is_unveil_active_ = 1;
    int idx = cur_task->unveil_count_++;
    cur_task->unveil_paths_[idx] = pdup;
    cur_task->unveil_perms_[idx] = perms;
    return 0;
}
bool is_open_pledge_ok(struct task *task, int flags)
{
    if (!task || !task->is_ring3_ || !task->is_pledge_active_)
        return true;
    u32 req = PLEDGE_STDIO;
    if ((flags & 3) == 0 || (flags & 2))
        req |= PLEDGE_RPATH;
    if (flags & (1 | 2 | 0x0200 | 0x0400))
        req |= PLEDGE_WPATH;
    if (flags & 0x0040)
        req |= PLEDGE_CPATH;
    if ((task->pledge_flags_ & req) == req)
        return true;
    sandbox__abort_pledge(task, SYS_OPEN);
    return false;
}
bool is_ioctl_pledge_ok(struct task *task, u64 req)
{
    if (!task || !task->is_ring3_ || !task->is_pledge_active_)
        return true;
    switch (req)
    {
    case TCGETS:
    case TIOCGWINSZ:
    case TIOCGPGRP:
    case FBIOGET_VSCREENINFO:
    case FBIOGET_FSCREENINFO:
    case TIOCGCONSOLE:
    case FIONREAD:
    case FIONBIO:
        if (task->pledge_flags_ & (PLEDGE_STDIO | PLEDGE_TTY | PLEDGE_UNIX))
            return true;
        break;
    case TCSETS:
    case TCSETSW:
    case TCSETSF:
    case TCXONC:
    case TCFLSH:
    case TIOCSPGRP:
    case TIOCGPTN:
    case TIOCSPTLCK:
        if (task->pledge_flags_ & (PLEDGE_TTY | PLEDGE_UNIX))
            return true;
        break;
    case BLKGETSIZE64:
    case BLKSSZGET:
    case LOOP_GET_INFO:
        if (task->pledge_flags_ & (PLEDGE_STDIO | PLEDGE_RPATH | PLEDGE_CONFIG | PLEDGE_UNIX))
            return true;
        break;
    case BLKFLSBUF:
    case BLKRRPART:
    case LOOP_SET_FD:
    case LOOP_CLR_FD:
    case LOOP_SET_FILE:
    case TIOCSCONSOLE:
        if (task->pledge_flags_ & PLEDGE_CONFIG)
            return true;
        break;
    default:
        if (task->pledge_flags_ & PLEDGE_UNIX)
            return true;
        break;
    }
    sandbox__abort_pledge(task, SYS_IOCTL);
    return false;
}
bool is_pledge_ok(struct task *task, u64 sys_num)
{
    if (!task || !task->is_ring3_ || !task->is_pledge_active_)
        return true;
    u32 req = 0;
    switch (sys_num)
    {
    case SYS_PRINT:
    case SYS_EXIT:
    case SYS_READ:
    case SYS_WRITE:
    case SYS_CLOSE:
    case SYS_BRK:
    case SYS_DUP:
    case SYS_DUP2:
    case SYS_DUP3:
    case SYS_PIPE:
    case SYS_PIPE2:
    case SYS_FCNTL:
    case SYS_LSEEK:
    case SYS_PREAD:
    case SYS_PWRITE:
    case SYS_FSTAT:
    case SYS_FTRUNCATE:
    case SYS_SYNC:
    case SYS_GETCWD:
    case SYS_TIME:
    case SYS_SYSINFO:
    case SYS_GETARGS:
    case SYS_GETRANDOM:
    case SYS_SLEEP:
    case SYS_YIELD:
    case SYS_ISATTY:
    case SYS_MMAP:
    case SYS_MUNMAP:
    case SYS_MADVISE:
    case SYS_MREMAP:
    case SYS_POLL:
    case SYS_GETUID:
    case SYS_GETEUID:
    case SYS_GETGID:
    case SYS_GETEGID:
    case SYS_GETGROUPS:
    case SYS_GETUSER:
    case SYS_GETPID:
    case SYS_GETPPID:
    case SYS_GETPGRP:
    case SYS_GETPGID:
    case SYS_GETCPU:
    case SYS_RTC:
    case SYS_CLOCK_GETTIME:
    case SYS_NANOSLEEP:
    case SYS_MPROTECT:
    case SYS_MSYNC:
    case SYS_UNAME:
    case SYS_SIGPROCMASK:
    case SYS_SIGACTION:
    case SYS_SIGRETURN:
    case SYS_SIGNAL:
    case SYS_SIGPENDING:
    case SYS_FLOCK:
    case SYS_EVENTFD:
    case SYS_TIMERFD_CREATE:
    case SYS_TIMERFD_SETTIME:
    case SYS_TIMERFD_GETTIME:
    case SYS_SETITIMER:
    case SYS_GETITIMER:
    case SYS_EPOLL_CREATE:
    case SYS_EPOLL_CTL:
    case SYS_EPOLL_WAIT:
    case SYS_PLEDGE:
    case SYS_UNVEIL:
    case SYS_UMASK:
    case SYS_THREAD_CREATE:
    case SYS_THREAD_EXIT:
    case SYS_FUTEX:
    case SYS_GETTID:
    case SYS_SET_TLS:
    case SYS_FDPATH:
    case SYS_TIN_HANDLE_CLOSE:
    case SYS_TIN_HANDLE_DUP:
    case SYS_TIN_HANDLE_INFO:
    case SYS_TIN_EVENT_CREATE:
    case SYS_TIN_EVENT_SIGNAL:
    case SYS_TIN_EVENT_RESET:
    case SYS_TIN_IO_READ:
    case SYS_TIN_IO_WRITE:
    case SYS_TIN_IO_PREAD:
    case SYS_TIN_IO_PWRITE:
    case SYS_TIN_PIPE_CREATE:
    case SYS_TIN_FS_SYNC:
    case SYS_TIN_CON_GET_MODE:
    case SYS_TIN_CON_SET_MODE:
    case SYS_TIN_CON_GET_SIZE:
    case SYS_TIN_WAIT:
    case SYS_TIN_TIMER_CREATE:
    case SYS_TIN_TIMER_SET:
    case SYS_TIN_CHAN_CREATE:
    case SYS_TIN_CHAN_SEND:
    case SYS_TIN_CHAN_RECV:
    case SYS_TIN_STARTINFO:
    case SYS_TIN_PROC_EXIT:
    case SYS_TIN_PROC_SELF:
    case SYS_TIN_THREAD_CREATE:
    case SYS_TIN_SANDBOX_APPLY:
    case SYS_TIN_RAND_FILL:
    case SYS_TIN_BLK_SUBVIEW:
    case SYS_TIN_BLK_INFO:
    case SYS_TIN_BLK_READ:
    case SYS_TIN_BLK_WRITE:
    case SYS_TIN_BLK_FLUSH:
    case SYS_TIN_MEM_MAP:
    case SYS_TIN_MEM_UNMAP:
    case SYS_TIN_MEM_PROTECT:
    case SYS_TIN_SHM_CREATE:
    case SYS_TIN_SHM_SEAL:
    case SYS_TIN_FUTEX_WAIT:
    case SYS_TIN_FUTEX_WAKE:
    case SYS_TIN_SYS_INFO:
        req = PLEDGE_STDIO;
        break;
    case SYS_OPEN:
    case SYS_TIN_FS_OPEN:
        if (task->pledge_flags_ & (PLEDGE_RPATH | PLEDGE_WPATH | PLEDGE_CPATH))
            return true;
        req = PLEDGE_RPATH;
        break;
    case SYS_STAT:
    case SYS_LSTAT:
    case SYS_READLINK:
    case SYS_READDIR:
    case SYS_READDIR_OFF:
    case SYS_CHDIR:
    case SYS_ACCESS:
    case SYS_TIN_FS_STAT:
    case SYS_TIN_FS_READDIR:
    case SYS_TIN_FS_READLINK:
    case SYS_TIN_FS_STATVFS:
        req = PLEDGE_RPATH;
        break;
    case SYS_MKDIR:
    case SYS_RMDIR:
    case SYS_UNLINK:
    case SYS_RENAME:
    case SYS_LINK:
    case SYS_SYMLINK:
    case SYS_TIN_FS_MKDIR:
    case SYS_TIN_FS_UNLINK:
    case SYS_TIN_FS_RENAME:
    case SYS_TIN_FS_LINK:
    case SYS_TIN_FS_SYMLINK:
        req = PLEDGE_CPATH;
        break;
    case SYS_DNS_RESOLVE:
    case SYS_TCP_CONNECT:
    case SYS_TCP_SEND:
    case SYS_TCP_RECV:
    case SYS_TCP_CLOSE:
    case SYS_TCP_STATUS:
    case SYS_TCP_DATA_AVAILABLE:
    case SYS_TCP_LISTEN:
    case SYS_TCP_ACCEPT:
    case SYS_UDP_BIND:
    case SYS_UDP_RECV:
    case SYS_UDP_SEND:
    case SYS_UDP_CLOSE:
    case SYS_NET_POLL:
    case SYS_NETINFO:
    case SYS_TIN_NET_TCP_LISTEN:
    case SYS_TIN_NET_TCP_ACCEPT:
    case SYS_TIN_NET_TCP_CONNECT:
    case SYS_TIN_NET_UDP_OPEN:
    case SYS_TIN_NET_UDP_SENDTO:
    case SYS_TIN_NET_UDP_RECVFROM:
        req = PLEDGE_INET;
        break;
    case SYS_SOCKET:
    case SYS_BIND:
    case SYS_LISTEN:
    case SYS_ACCEPT:
    case SYS_ACCEPT4:
    case SYS_CONNECT:
    case SYS_SOCKETPAIR:
    case SYS_SENDTO:
    case SYS_RECVFROM:
    case SYS_SENDMSG:
    case SYS_RECVMSG:
    case SYS_SHUTDOWN:
    case SYS_SETSOCKOPT:
    case SYS_GETSOCKOPT:
    case SYS_GETSOCKNAME:
    case SYS_GETPEERNAME:
        if (task->pledge_flags_ & (PLEDGE_INET | PLEDGE_UNIX))
            return true;
        req = PLEDGE_UNIX;
        break;
    case SYS_SHM_CREATE:
    case SYS_SHM_MAP:
    case SYS_SHM_DESTROY:
        req = PLEDGE_UNIX;
        break;
    case SYS_IOCTL:
        if (task->pledge_flags_ & (PLEDGE_STDIO | PLEDGE_TTY | PLEDGE_UNIX))
            return true;
        req = PLEDGE_TTY;
        break;
    case SYS_EXEC:
    case SYS_EXECVE:
    case SYS_TIN_PROC_SPAWN:
        req = PLEDGE_EXEC;
        break;
    case SYS_TGKILL:
        if (task->pledge_flags_ & (PLEDGE_STDIO | PLEDGE_PROC))
            return true;
        req = PLEDGE_PROC;
        break;
    case SYS_FORK:
    case SYS_KILL:
    case SYS_WAITPID:
    case SYS_SETSID:
    case SYS_SETPGID:
    case SYS_TIN_PROC_EXIT_CODE:
    case SYS_TIN_PROC_KILL:
    case SYS_TIN_PROC_SIGNAL:
    case SYS_TIN_PROC_LIST:
        req = PLEDGE_PROC;
        break;
    case SYS_CHMOD:
    case SYS_FCHMOD:
    case SYS_CHOWN:
    case SYS_LCHOWN:
    case SYS_FCHOWN:
    case SYS_TIN_FS_CHMOD:
    case SYS_TIN_FS_CHOWN:
    case SYS_TIN_FS_CHFLAGS:
        if (task->pledge_flags_ & (PLEDGE_FATTR | PLEDGE_CONFIG))
            return true;
        req = PLEDGE_FATTR;
        break;
    case SYS_SETUID:
    case SYS_SETGID:
    case SYS_SETRESUID:
    case SYS_SETRESGID:
    case SYS_SETGROUPS:
        if (task->pledge_flags_ & (PLEDGE_ID | PLEDGE_CONFIG))
            return true;
        req = PLEDGE_ID;
        break;
    case SYS_CHROOT:
    case SYS_POWEROFF:
    case SYS_MOUNT:
    case SYS_UMOUNT:
    case SYS_TIN_SYS_MOUNT:
    case SYS_TIN_SYS_UMOUNT:
    case SYS_TIN_BLK_ENUM:
    case SYS_TIN_BLK_OPEN:
    case SYS_TIN_BLK_RESCAN:
    case SYS_POSIX_CTRL:
        req = PLEDGE_CONFIG;
        break;
    case SYS_UTIME:
        if (task->pledge_flags_ & (PLEDGE_FATTR | PLEDGE_WPATH | PLEDGE_CONFIG))
            return true;
        req = PLEDGE_FATTR;
        break;
    case SYS_TIN_FS_TRUNCATE:
        req = PLEDGE_WPATH;
        break;
    case SYS_CHFLAGS:
        if (task->pledge_flags_ & (PLEDGE_RPATH | PLEDGE_CONFIG))
            return true;
        req = PLEDGE_RPATH;
        break;
    default:
        sandbox__abort_pledge(task, sys_num);
        return false;
    }
    if ((task->pledge_flags_ & req) == req)
        return true;
    sandbox__abort_pledge(task, sys_num);
    return false;
}
bool is_unveil_safe_ok(struct task *task, const char *safe_path, u32 req_perms)
{
    if (!task || !task->is_ring3_ || !safe_path)
        return true;
    if (task->vm_)
    {
        irq_flags_t sf;
        spin_lock_irqsave(&task->vm_->sandbox_lock__, &sf);
        if (!task->vm_->is_unveil_active_)
        {
            spin_unlock_irqrestore(&task->vm_->sandbox_lock__, sf);
            return true;
        }
        if (!task->vm_->unveil_paths_)
        {
            spin_unlock_irqrestore(&task->vm_->sandbox_lock__, sf);
            return false;
        }
        int best_len = -1;
        u32 best_perms = 0;
        for (int i = 0; i < task->vm_->unveil_count_; i++)
        {
            if (task->vm_->unveil_paths_[i] && is_path_prefix(safe_path, task->vm_->unveil_paths_[i]))
            {
                int plen = (int)strlen(task->vm_->unveil_paths_[i]);
                if (plen > best_len)
                {
                    best_len = plen;
                    best_perms = task->vm_->unveil_perms_[i];
                }
            }
        }
        spin_unlock_irqrestore(&task->vm_->sandbox_lock__, sf);
        if (best_len < 0)
            return false;
        return (best_perms & req_perms) == req_perms;
    }
    if (!task->is_unveil_active_)
        return true;
    if (!task->unveil_paths_)
        return false;
    int best_len = -1;
    u32 best_perms = 0;
    for (int i = 0; i < task->unveil_count_; i++)
    {
        if (task->unveil_paths_[i] && is_path_prefix(safe_path, task->unveil_paths_[i]))
        {
            int plen = (int)strlen(task->unveil_paths_[i]);
            if (plen > best_len)
            {
                best_len = plen;
                best_perms = task->unveil_perms_[i];
            }
        }
    }
    if (best_len < 0)
        return false;
    return (best_perms & req_perms) == req_perms;
}
bool is_unveil_ok(struct task *task, const char *path, u32 req_perms)
{
    if (!task || !task->is_ring3_ || !task->is_unveil_active_ || !path)
        return true;
    char *norm = vfs__path_alloc();
    if (!norm)
        return false;
    sandbox__norm_path(path, task->cwd_, norm, VFS_PATH_MAX);
    bool ok = is_unveil_safe_ok(task, norm, req_perms);
    vfs__path_free(norm);
    return ok;
}
bool is_unveil_canon_ok(struct task *task, const char *path, bool is_follow_last, u32 req_perms, int *out_err)
{
    if (!task || !task->is_ring3_ || !task->is_unveil_active_ || !path)
        return true;
    if (!is_unveil_ok(task, path, req_perms))
    {
        if (out_err)
            *out_err = -err_acces;
        return false;
    }
    char *canon = vfs__path_alloc();
    if (!canon)
    {
        if (out_err)
            *out_err = -err_nomem;
        return false;
    }
    int rc = vfs__resolve_canon(path, is_follow_last, canon, VFS_PATH_MAX);
    if (rc < 0)
    {
        vfs__path_free(canon);
        if (out_err)
            *out_err = rc;
        return false;
    }
    bool ok = is_unveil_safe_ok(task, canon, req_perms);
    vfs__path_free(canon);
    if (!ok)
    {
        if (out_err)
            *out_err = -err_acces;
        return false;
    }
    return true;
}

// end