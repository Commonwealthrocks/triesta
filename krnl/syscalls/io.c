// io.c
// last updated: 27/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "posix/fcntl.h"
#include "posix/signal.h"
#include "posix/termios.h"
#include "security/sandbox.h"
#include "fs/vfs.h"
#include "fs/devfs.h"
#include "fs/flock.h"
#include "fs/pipe.h"
#include "core/serial.h"
#include "mm/heap.h"
#include "drivers/keyboard.h"
#include "drivers/terminal.h"
#include "drivers/video.h"
#include "core/task.h"
#include "dlib/string.h"
static bool is_io_unveil_ok(const char *path, bool is_follow_last, u32 req_perms, int *out_err)
{
    return is_unveil_canon_ok(cur_task, path, is_follow_last, req_perms, out_err);
}
static isize io_copy_user_path(u64 user_ptr, char **out_buf)
{
    char *kpath = vfs__path_alloc();
    if (!kpath)
        return -err_nomem;
    isize plen = uaccess__str_from_user(kpath, (const char *)user_ptr, VFS_PATH_MAX);
    if (plen < 0)
    {
        vfs__path_free(kpath);
        return plen;
    }
    *out_buf = kpath;
    return plen;
}
u64 sys_open_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int flags = (int)arg2;
    int mode = (int)arg3;
    if (!is_open_pledge_ok(cur_task, flags))
    {
        vfs__path_free(kpath);
        if (cur_task && cur_task->state_ == _task_dead)
            task__terminate_cur(128 + 9, 9);
        return (u64)-err_perm;
    }
    u32 req_perms = UNVEIL_READ;
    if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND))
        req_perms |= UNVEIL_WRITE;
    if (flags & O_CREAT)
        req_perms |= UNVEIL_CREATE;
    bool follow_last = !(flags & O_NOFOLLOW) && ((flags & (O_CREAT | O_EXCL)) != (O_CREAT | O_EXCL));
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, follow_last, req_perms, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    if (flags & 0x0040)
    {
        int creation_mode = (mode & 0777);
        u32 um = (cur_task && cur_task->is_ring3_) ? (cur_task->umask_ & 0777U) : 022U;
        creation_mode &= (int)(~um & 0777U);
        flags = (flags & ~0x3FF00000) | 0x20000000 | ((creation_mode & 0777) << 20);
    }
    int res = vfs__open(kpath, flags);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_pipe_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    void *user_fds = (void *)arg1;
    if (!user_fds)
        return (u64)-err_fault;
    int kfds[2];
    int res = mk_pipe(kfds);
    if (res < 0)
        return (u64)res;
    if (uaccess__to_user(user_fds, kfds, sizeof(kfds)) != 0)
    {
        vfs__close(kfds[0]);
        vfs__close(kfds[1]);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_pipe2_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    void *user_fds = (void *)arg1;
    if (!user_fds)
        return (u64)-err_fault;
    int kfds[2];
    int res = mk_pipe_flags(kfds, (int)arg2);
    if (res < 0)
        return (u64)res;
    if (uaccess__to_user(user_fds, kfds, sizeof(kfds)) != 0)
    {
        vfs__close(kfds[0]);
        vfs__close(kfds[1]);
        return (u64)-err_fault;
    }
    return 0;
}
static u64 handle_tty_read(u8 *user_buf, int count)
{
    u8 kbuf[4096];
    int total = 0;
    while (total < count)
    {
        int chunk = count - total;
        if (chunk > (int)sizeof(kbuf))
            chunk = (int)sizeof(kbuf);
        int res = console__tty_read(kbuf, (u32)chunk, false);
        if (res < 0)
            return total > 0 ? (u64)total : (u64)res;
        if (res == 0)
            break;
        if (uaccess__to_user(user_buf + total, kbuf, (u64)res) != 0)
            return total > 0 ? (u64)total : (u64)-err_fault;
        total += res;
        if (res < chunk || kbuf[res - 1] == '\n')
            break;
    }
    return (u64)total;
}
u64 sys_read_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    u8 *buf = (u8 *)arg2;
    if (arg3 > 16ULL * 1024ULL * 1024ULL)
        arg3 = 16ULL * 1024ULL * 1024ULL;
    if (arg3 == 0)
    {
        if (fd == 0 && !is_vfs_redirected(0))
            return 0;
        struct vfs_node *node = vfs__get_fd(fd);
        if (!node)
            return (u64)-err_badf;
        int err = ((node->flags_ & 3) == O_WRONLY) ? -err_badf : (((node->mode_ & 0170000U) == 0040000U) ? -err_isdir : 0);
        vfs__rel_node(node);
        return (u64)err;
    }
    int count = (int)arg3;
    if (fd == 0 && !is_vfs_redirected(0))
    {
        if (!buf)
            return (u64)-err_fault;
        return handle_tty_read(buf, count);
    }
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return (u64)-err_badf;
    if ((node->flags_ & 3) == O_WRONLY)
    {
        vfs__rel_node(node);
        return (u64)-err_badf;
    }
    if ((node->mode_ & 0170000U) == 0040000U)
    {
        vfs__rel_node(node);
        return (u64)-err_isdir;
    }
    if (!buf)
    {
        vfs__rel_node(node);
        return (u64)-err_fault;
    }
    bool is_stream = (node->is_socket_ || node->is_pty_ || is_pipe_node(node));
    u8 stack_buf[4096];
    int cap = (int)sizeof(stack_buf);
    u8 *big_buf = 0;
    if (count > 4096)
    {
        int want_cap = (count > 32768) ? 32768 : count;
        big_buf = (u8 *)malloc_kern((usize)want_cap);
        if (big_buf)
            cap = want_cap;
    }
    u8 *kbuf = big_buf ? big_buf : stack_buf;
    int total = 0;
    u64 ret_val = 0;
    while (total < count)
    {
        int chunk = count - total;
        if (chunk > cap)
            chunk = cap;
        int res = vfs__read_node(node, kbuf, chunk);
        if (res < 0)
        {
            ret_val = total > 0 ? (u64)total : (u64)res;
            goto read_done;
        }
        if (res == 0)
            break;
        if (uaccess__to_user(buf + total, kbuf, (u64)res) != 0)
        {
            ret_val = total > 0 ? (u64)total : (u64)-err_fault;
            goto read_done;
        }
        total += res;
        if (is_stream || res < chunk)
            break;
    }
    ret_val = (u64)total;
read_done:
    if (big_buf)
        mfree_kern(big_buf);
    vfs__rel_node(node);
    return ret_val;
}
static usize utf8_seq_len_if_valid(const u8 *s, usize avail)
{
    if (!s || avail == 0)
        return 0;
    u8 b0 = s[0];
    if (b0 >= 0xC2 && b0 <= 0xDF && avail >= 2)
    {
        if (s[1] >= 0x80 && s[1] <= 0xBF)
            return 2;
    }
    else if (b0 >= 0xE0 && b0 <= 0xEF && avail >= 3)
    {
        if (s[1] >= 0x80 && s[1] <= 0xBF && s[2] >= 0x80 && s[2] <= 0xBF)
            return 3;
    }
    else if (b0 >= 0xF0 && b0 <= 0xF4 && avail >= 4)
    {
        if (s[1] >= 0x80 && s[1] <= 0xBF && s[2] >= 0x80 && s[2] <= 0xBF && s[3] >= 0x80 && s[3] <= 0xBF)
            return 4;
    }
    return 0;
}
static int sanitize_console_chunk(const u8 *src, int len, char *out_buf)
{
    int out = 0;
    int i = 0;
    while (i < len)
    {
        u8 b = src[i];
        if (b == '\0')
        {
            i++;
            continue;
        }
        if (b >= 0x80)
        {
            usize ulen = utf8_seq_len_if_valid(src + i, (usize)(len - i));
            if (ulen > 0)
            {
                for (usize k = 0; k < ulen; k++)
                    out_buf[out++] = (char)src[i + (int)k];
                i += (int)ulen;
                continue;
            }
            // replace invalid / isolated C1 control bytes so raw binary writes
            // cannot stall host serial terminals in DCS / CSI modes
            out_buf[out++] = '.';
            i++;
            continue;
        }
        if (b == 0x7F || (b < 32 && b != '\a' && b != '\b' && b != '\t' && b != '\n' && b != '\r' && b != '\033'))
        {
            out_buf[out++] = '.';
            i++;
            continue;
        }
        out_buf[out++] = (char)b;
        i++;
    }
    out_buf[out] = '\0';
    return out;
}
u64 sys_write_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    const u8 *buf = (const u8 *)arg2;
    if (arg3 > 16ULL * 1024ULL * 1024ULL)
        arg3 = 16ULL * 1024ULL * 1024ULL;
    if (arg3 == 0)
    {
        if ((fd == 1 || fd == 2) && !is_vfs_redirected(fd))
            return 0;
        struct vfs_node *node = vfs__get_fd(fd);
        if (!node)
            return (u64)-err_badf;
        int err = ((node->flags_ & (O_WRONLY | O_RDWR)) == 0) ? -err_badf : 0;
        vfs__rel_node(node);
        return (u64)err;
    }
    int count = (int)arg3;
    if ((fd == 1 || fd == 2) && !is_vfs_redirected(fd))
    {
        if (!buf)
            return (u64)-err_fault;
        int bg_rc = console__check_bg_write();
        if (bg_rc < 0)
            return (u64)bg_rc;
        console__wait_unpaused();
        int written = 0;
        u8 temp[1024];
        char clean[1024];
        while (written < count)
        {
            if (cur_task && task__pending_unblocked(cur_task))
                return written > 0 ? (u64)written : (u64)-err_intr;
            int chunk = count - written;
            if (chunk > 255)
                chunk = 255;
            if (uaccess__from_user(temp, buf + written, (u64)chunk) != 0)
                return written > 0 ? (u64)written : (u64)-err_fault;
            if (count - written > 255)
            {
                for (int b = chunk - 1; b >= chunk - 16 && b > 0; b--)
                {
                    if (temp[b] == '\033')
                    {
                        chunk = b;
                        break;
                    }
                }
                for (int b = chunk - 1; b >= chunk - 3 && b > 0; b--)
                {
                    u8 lead = temp[b];
                    if (lead >= 0xC2 && lead <= 0xF4)
                    {
                        int need = (lead < 0xE0) ? 2 : (lead < 0xF0) ? 3
                                                                     : 4;
                        if (b + need > chunk)
                            chunk = b;
                        break;
                    }
                }
            }
            if (sanitize_console_chunk(temp, chunk, clean) > 0)
                term__print(clean);
            written += chunk;
        }
        return (u64)count;
    }
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return (u64)-err_badf;
    if ((node->flags_ & (O_WRONLY | O_RDWR)) == 0)
    {
        vfs__rel_node(node);
        return (u64)-err_badf;
    }
    if (!buf)
    {
        vfs__rel_node(node);
        return (u64)-err_fault;
    }
    u8 stack_buf[4096];
    int cap = (int)sizeof(stack_buf);
    u8 *big_buf = 0;
    if (count > 4096)
    {
        int want_cap = (count > 32768) ? 32768 : count;
        big_buf = (u8 *)malloc_kern((usize)want_cap);
        if (big_buf)
            cap = want_cap;
    }
    u8 *kbuf = big_buf ? big_buf : stack_buf;
    int total = 0;
    u64 ret_val = 0;
    while (total < count)
    {
        int chunk = count - total;
        if (chunk > cap)
            chunk = cap;
        if (uaccess__from_user(kbuf, buf + total, (u64)chunk) != 0)
        {
            ret_val = total > 0 ? (u64)total : (u64)-err_fault;
            goto write_done;
        }
        int res = vfs__write_node(node, kbuf, chunk);
        if (res < 0)
        {
            if (res == -err_pipe && total == 0 && !node->is_socket_ && cur_task && cur_task->is_ring3_)
                task__send_sig(cur_task, SIGPIPE);
            ret_val = total > 0 ? (u64)total : (u64)res;
            goto write_done;
        }
        total += res;
        if (res < chunk)
            break;
    }
    ret_val = (u64)total;
write_done:
    if (big_buf)
        mfree_kern(big_buf);
    vfs__rel_node(node);
    return ret_val;
}
u64 sys_close_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (arg1 >= (u64)MAX_FD)
        return (u64)-err_badf;
    return (u64)vfs__close((int)arg1);
}
u64 sys_dup2_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (arg1 >= (u64)MAX_FD || arg2 >= (u64)MAX_FD)
        return (u64)-err_badf;
    return (u64)vfs__dup2((int)arg1, (int)arg2);
}
u64 sys_dup3_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (arg1 >= (u64)MAX_FD || arg2 >= (u64)MAX_FD)
        return (u64)-err_badf;
    return (u64)vfs__dup3((int)arg1, (int)arg2, (int)arg3);
}
u64 sys_readdir_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    struct vfs_dirent *entries = (struct vfs_dirent *)arg2;
    if (!entries)
    {
        vfs__path_free(kpath);
        return (u64)-err_fault;
    }
    if (arg3 == 0 || arg3 > 1024ULL)
    {
        vfs__path_free(kpath);
        return (u64)-err_inval;
    }
    int max_entries = (int)arg3;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, true, UNVEIL_READ, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    struct vfs_dirent *kentries = (struct vfs_dirent *)malloc_kern(
        sizeof(struct vfs_dirent) * (u64)max_entries);
    if (!kentries)
    {
        vfs__path_free(kpath);
        return (u64)-err_nomem;
    }
    memset(kentries, 0, sizeof(struct vfs_dirent) * (u64)max_entries);
    int res = vfs__readdir(kpath, kentries, max_entries);
    vfs__path_free(kpath);
    if (res > 0)
    {
        if (uaccess__to_user(entries, kentries, sizeof(struct vfs_dirent) * (u64)res) != 0)
        {
            mfree_kern(kentries);
            return (u64)-err_fault;
        }
    }
    mfree_kern(kentries);
    return (u64)res;
}
u64 sys_readdir_off_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_readdir_off_args ka;
    if (!arg1 || uaccess__from_user(&ka, (const void *)arg1, sizeof(ka)) != 0)
        return (u64)-err_fault;
    if (!ka.path_ || !ka.entries_)
        return (u64)-err_fault;
    if (ka.max_entries_ == 0 || ka.max_entries_ > 1024ULL)
        return (u64)-err_inval;
    char *kpath = 0;
    isize plen = io_copy_user_path((u64)ka.path_, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, true, UNVEIL_READ, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int max_entries = (int)ka.max_entries_;
    struct vfs_dirent *kentries = (struct vfs_dirent *)malloc_kern(
        sizeof(struct vfs_dirent) * (u64)max_entries);
    if (!kentries)
    {
        vfs__path_free(kpath);
        return (u64)-err_nomem;
    }
    memset(kentries, 0, sizeof(struct vfs_dirent) * (u64)max_entries);
    int res = vfs__readdir_off(kpath, ka.offset_, kentries, max_entries);
    vfs__path_free(kpath);
    if (res > 0)
    {
        if (uaccess__to_user(ka.entries_, kentries, sizeof(struct vfs_dirent) * (u64)res) != 0)
        {
            mfree_kern(kentries);
            return (u64)-err_fault;
        }
    }
    mfree_kern(kentries);
    return (u64)res;
}
u64 sys_chdir_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, true, UNVEIL_READ, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int res = vfs__chdir(kpath);
    vfs__path_free(kpath);
    if (res == 0 && cur_task)
        task__sync_tgid_fs(cur_task);
    return (u64)res;
}
u64 sys_getcwd_handler(u64 arg1, u64 arg2, u64 arg3)
{
    void *user_buf = (void *)arg1;
    int win_mode = (int)arg3;
    if (!user_buf || arg2 == 0 || arg2 > 0x7FFFFFFFULL)
        return (u64)-err_inval;
    int size = (int)arg2;
    char *kbuf = vfs__path_alloc();
    if (!kbuf)
        return (u64)-err_nomem;
    if (win_mode == 1)
    {
        vfs__getcwd_win(kbuf, VFS_PATH_MAX);
    }
    else
    {
        const char *cwd = vfs__getcwd();
        if (!cwd || cwd[0] == '\0')
            cwd = "/";
        int i = 0;
        while (cwd[i] && i < VFS_PATH_MAX - 1)
        {
            kbuf[i] = cwd[i];
            i++;
        }
        kbuf[i] = '\0';
    }
    int len = (int)strlen(kbuf) + 1;
    if (len > size)
    {
        vfs__path_free(kbuf);
        return (u64)-err_range;
    }
    int rc = uaccess__to_user(user_buf, kbuf, (u64)len);
    vfs__path_free(kbuf);
    return (rc != 0) ? (u64)-err_fault : 0;
}
u64 sys_mkdir_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, false, UNVEIL_CREATE | UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    u32 mode = (u32)(arg2 & 0777ULL);
    int res = vfs__mkdir_mode(kpath, mode);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_unlink_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, false, UNVEIL_CREATE | UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int res = vfs__unlink(kpath);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_rename_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char *kold = 0;
    char *knew = 0;
    isize r1 = io_copy_user_path(arg1, &kold);
    if (r1 < 0)
        return (u64)r1;
    isize r2 = io_copy_user_path(arg2, &knew);
    if (r2 < 0)
    {
        vfs__path_free(kold);
        return (u64)r2;
    }
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kold, false, UNVEIL_CREATE | UNVEIL_WRITE, &uerr) ||
        !is_io_unveil_ok(knew, false, UNVEIL_CREATE | UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kold);
        vfs__path_free(knew);
        return (u64)uerr;
    }
    int res = vfs__rename(kold, knew);
    vfs__path_free(kold);
    vfs__path_free(knew);
    return (u64)res;
}
static u64 run_stat_syscall(u64 user_path, u64 user_st, bool is_lstat)
{
    char *kpath = 0;
    isize plen = io_copy_user_path(user_path, &kpath);
    if (plen < 0)
        return (u64)plen;
    void *dst = (void *)user_st;
    if (!dst)
    {
        vfs__path_free(kpath);
        return (u64)-err_fault;
    }
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, !is_lstat, UNVEIL_READ, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    struct stat kst;
    int res = is_lstat ? vfs__lstat(kpath, &kst) : vfs__stat(kpath, &kst);
    vfs__path_free(kpath);
    if (res < 0)
        return (u64)res;
    if (uaccess__to_user(dst, &kst, sizeof(struct stat)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_stat_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    return run_stat_syscall(arg1, arg2, false);
}
u64 sys_lstat_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    return run_stat_syscall(arg1, arg2, true);
}
u64 sys_link_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char *kold = 0;
    char *knew = 0;
    isize r1 = io_copy_user_path(arg1, &kold);
    if (r1 < 0)
        return (u64)r1;
    isize r2 = io_copy_user_path(arg2, &knew);
    if (r2 < 0)
    {
        vfs__path_free(kold);
        return (u64)r2;
    }
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kold, false, UNVEIL_READ, &uerr) ||
        !is_io_unveil_ok(knew, false, UNVEIL_CREATE | UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kold);
        vfs__path_free(knew);
        return (u64)uerr;
    }
    int res = vfs__link(kold, knew);
    vfs__path_free(kold);
    vfs__path_free(knew);
    return (u64)res;
}
u64 sys_symlink_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char *ktarget = 0;
    char *klink = 0;
    isize r1 = io_copy_user_path(arg1, &ktarget);
    if (r1 < 0)
        return (u64)r1;
    isize r2 = io_copy_user_path(arg2, &klink);
    if (r2 < 0)
    {
        vfs__path_free(ktarget);
        return (u64)r2;
    }
    int uerr = -err_acces;
    if (!is_io_unveil_ok(klink, false, UNVEIL_CREATE | UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(ktarget);
        vfs__path_free(klink);
        return (u64)uerr;
    }
    int res = vfs__symlink(ktarget, klink);
    vfs__path_free(ktarget);
    vfs__path_free(klink);
    return (u64)res;
}
u64 sys_readlink_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    void *user_buf = (void *)arg2;
    i64 bufsiz = (i64)arg3;
    if (!user_buf)
    {
        vfs__path_free(kpath);
        return (u64)-err_fault;
    }
    if (bufsiz <= 0)
    {
        vfs__path_free(kpath);
        return (u64)-err_inval;
    }
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, false, UNVEIL_READ, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    char *kbuf = vfs__path_alloc();
    if (!kbuf)
    {
        vfs__path_free(kpath);
        return (u64)-err_nomem;
    }
    int cap = (bufsiz > (i64)VFS_PATH_MAX) ? VFS_PATH_MAX : (int)bufsiz;
    int len = vfs__readlink(kpath, kbuf, cap);
    vfs__path_free(kpath);
    if (len < 0)
    {
        vfs__path_free(kbuf);
        return (u64)len;
    }
    int rc = (len > 0) ? uaccess__to_user(user_buf, kbuf, (u64)len) : 0;
    vfs__path_free(kbuf);
    return (rc != 0) ? (u64)-err_fault : (u64)len;
}
u64 sys_getargs_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    void *user_buf = (void *)arg1;
    if (!cur_task)
        return (u64)-err_perm;
    if (!user_buf || arg2 == 0 || arg2 > 0x7FFFFFFFULL)
        return (u64)-err_inval;
    int size = (int)arg2;
    int len = (int)strlen(cur_task->cmdline_) + 1;
    if (len <= size)
    {
        if (uaccess__to_user(user_buf, cur_task->cmdline_, (u64)len) != 0)
            return (u64)-err_fault;
        return 0;
    }
    if (size > 1 && uaccess__to_user(user_buf, cur_task->cmdline_, (u64)(size - 1)) != 0)
        return (u64)-err_fault;
    char nul = '\0';
    if (uaccess__to_user((char *)user_buf + (size - 1), &nul, 1) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_isatty_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (arg1 >= (u64)MAX_FD)
        return (u64)-err_badf;
    int fd = (int)arg1;
    struct vfs_node *node = vfs__get_fd(fd);
    if (node)
    {
        bool is_tty = (node->is_pty_ == 2 || dev__is_tty(node));
        vfs__rel_node(node);
        return is_tty ? 1ULL : (u64)-err_notty;
    }
    if (fd == 0 || fd == 1 || fd == 2)
        return is_vfs_redirected(fd) ? (u64)-err_badf : 1ULL;
    return (u64)-err_badf;
}
u64 sys_chmod_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, true, UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int res = vfs__chmod(kpath, (u32)arg2);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_chown_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, true, UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int res = vfs__chown(kpath, (u32)arg2, (u32)arg3);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_fchown_handler(u64 arg1, u64 arg2, u64 arg3)
{
    return (u64)vfs__fchown((int)arg1, (u32)arg2, (u32)arg3);
}
u64 sys_ioctl_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if (arg1 >= (u64)MAX_FD)
        return (u64)-err_badf;
    int fd = (int)arg1;
    {
        struct vfs_node *chk = vfs__get_fd(fd);
        bool is_open = (chk != 0) || (fd <= 2 && !is_vfs_redirected(fd));
        if (chk)
            vfs__rel_node(chk);
        if (!is_open)
            return (u64)-err_badf;
    }
    u64 req = arg2;
    void *arg = (void *)arg3;
    if (req == TCFLSH || req == TCXONC || req == TIOCSCTTY || req == 0x5422ULL || req == BLKFLSBUF || req == BLKRRPART || req == LOOP_CLR_FD || req == LOOP_SET_FD)
    {
        if (req == TCFLSH)
        {
            struct vfs_node *node = vfs__get_fd(fd);
            bool is_con = (!node && fd == 0 && !is_vfs_redirected(0)) || (node && dev__is_tty(node));
            if (node)
                vfs__rel_node(node);
            if (is_con)
            {
                int sel = (int)arg3;
                if (sel == TCIFLUSH || sel == TCIOFLUSH)
                    console__flush_input();
                return 0;
            }
        }
        return (u64)vfs__ioctl(fd, req, arg);
    }
    u64 arg_size = 0;
    bool is_copy_in = false;
    bool is_copy_out = false;
    if (req == TCGETS)
    {
        arg_size = sizeof(struct termios);
        is_copy_out = true;
    }
    else if (req == TCSETS || req == TCSETSW || req == TCSETSF)
    {
        arg_size = sizeof(struct termios);
        is_copy_in = true;
    }
    else if (req == TIOCGWINSZ)
    {
        arg_size = sizeof(struct winsize);
        is_copy_out = true;
    }
    else if (req == TIOCSWINSZ)
    {
        arg_size = sizeof(struct winsize);
        is_copy_in = true;
    }
    else if (req == TIOCGPGRP || req == FIONREAD || req == TIOCGPTN || req == BLKSSZGET)
    {
        arg_size = sizeof(int);
        is_copy_out = true;
    }
    else if (req == TIOCSPGRP || req == FIONBIO || req == TIOCSPTLCK)
    {
        arg_size = sizeof(int);
        is_copy_in = true;
    }
    else if (req == BLKGETSIZE64)
    {
        arg_size = sizeof(u64);
        is_copy_out = true;
    }
    else if (req == LOOP_SET_FILE)
    {
        arg_size = 256;
        is_copy_in = true;
    }
    else if (req == LOOP_GET_INFO)
    {
        arg_size = sizeof(struct loop_info_data);
        is_copy_out = true;
    }
    else if (req == FBIOGET_VSCREENINFO)
    {
        arg_size = sizeof(struct fb_var_screeninfo);
        is_copy_out = true;
    }
    else if (req == FBIOGET_FSCREENINFO)
    {
        arg_size = sizeof(struct fb_fix_screeninfo);
        is_copy_out = true;
    }
    else if (req == TIOCGCONSOLE)
    {
        arg_size = 512;
        is_copy_out = true;
    }
    else if (req == TIOCSCONSOLE)
    {
        arg_size = sizeof(struct console_ctl_req);
        is_copy_in = true;
    }
    else
    {
        return (u64)-err_notty;
    }
    u8 karg[512];
    if (arg_size > sizeof(karg))
        return (u64)-err_inval;
    memset(karg, 0, sizeof(karg));
    if (is_copy_in)
    {
        if (!arg)
            return (u64)-err_fault;
        if (req == LOOP_SET_FILE)
        {
            isize lrc = uaccess__str_from_user((char *)karg, (const char *)arg, 256);
            if (lrc < 0)
                return (u64)lrc;
            int uerr = -err_acces;
            if (!is_io_unveil_ok((const char *)karg, true, UNVEIL_READ | UNVEIL_WRITE, &uerr))
                return (u64)uerr;
        }
        else if (uaccess__from_user(karg, arg, arg_size) != 0)
            return (u64)-err_fault;
    }
    else if (is_copy_out && !arg)
    {
        return (u64)-err_fault;
    }
    int res = vfs__ioctl(fd, req, arg ? (void *)karg : 0);
    if (res >= 0 && is_copy_out && arg)
    {
        if (uaccess__to_user(arg, karg, arg_size) != 0)
            return (u64)-err_fault;
    }
    return (u64)res;
}
u64 sys_access_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, true, UNVEIL_READ, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int res = vfs__access(kpath, (int)arg2);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_lseek_handler(u64 arg1, u64 arg2, u64 arg3)
{
    return (u64)vfs__seek2((int)arg1, (i64)arg2, (int)arg3);
}
u64 sys_fstat_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int fd = (int)arg1;
    void *user_st = (void *)arg2;
    if (!user_st)
        return (u64)-err_fault;
    struct stat kst;
    int res = vfs__fstat(fd, &kst);
    if (res < 0)
        return (u64)res;
    if (uaccess__to_user(user_st, &kst, sizeof(struct stat)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_dup_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    return (u64)vfs__dup_min((int)arg1, 0, 0);
}
u64 sys_fcntl_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    int cmd = (int)arg2;
    if (cmd == F_GETLK || cmd == F_SETLK || cmd == F_SETLKW)
    {
        struct kflock *user_fl = (struct kflock *)arg3;
        if (!user_fl)
            return (u64)-err_fault;
        struct kflock kfl;
        if (uaccess__from_user(&kfl, user_fl, sizeof(kfl)) != 0)
            return (u64)-err_fault;
        struct vfs_node *node = vfs__get_fd(fd);
        if (!node)
            return (u64)-err_badf;
        int rc = flock__posix(node, cmd, &kfl);
        vfs__rel_node(node);
        if (rc == 0 && cmd == F_GETLK)
        {
            if (uaccess__to_user(user_fl, &kfl, sizeof(kfl)) != 0)
                return (u64)-err_fault;
        }
        return (u64)rc;
    }
    return (u64)vfs__fcntl(fd, cmd, (i64)arg3);
}
u64 sys_rmdir_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, false, UNVEIL_CREATE | UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int res = vfs__rmdir(kpath);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_ftruncate_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if ((i64)arg2 < 0)
        return (u64)-err_inval;
    return (u64)vfs__ftruncate((int)arg1, arg2);
}
u64 sys_sync_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    vfs__sync();
    return 0;
}
u64 sys_umask_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (!cur_task)
        return 022ULL;
    u32 prev = cur_task->umask_ & 0777U;
    if (arg1 != ~0ULL)
    {
        cur_task->umask_ = (u32)arg1 & 0777U;
        task__sync_tgid_fs(cur_task);
    }
    return (u64)prev;
}
u64 sys_fchmod_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    return (u64)vfs__fchmod((int)arg1, (u32)arg2);
}
u64 sys_chflags_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int op = (int)arg2;
    if (op == CHFLAGS_GET)
    {
        int uerr = -err_acces;
        if (!is_io_unveil_ok(kpath, true, UNVEIL_READ, &uerr))
        {
            vfs__path_free(kpath);
            return (u64)uerr;
        }
        if (!arg3)
        {
            vfs__path_free(kpath);
            return (u64)-err_fault;
        }
        u32 fl = 0;
        int res = vfs__getflags(kpath, &fl);
        vfs__path_free(kpath);
        if (res < 0)
            return (u64)res;
        if (uaccess__to_user((void *)arg3, &fl, sizeof(fl)) != 0)
            return (u64)-err_fault;
        return 0;
    }
    if (op == CHFLAGS_SET)
    {
        if (cur_task && cur_task->is_ring3_ &&
            cur_task->is_pledge_active_ &&
            !(cur_task->pledge_flags_ & PLEDGE_CONFIG))
        {
            vfs__path_free(kpath);
            return (u64)-err_perm;
        }
        int uerr = -err_acces;
        if (!is_io_unveil_ok(kpath, true, UNVEIL_WRITE, &uerr))
        {
            vfs__path_free(kpath);
            return (u64)uerr;
        }
        int res = vfs__setflags(kpath, (u32)arg3);
        vfs__path_free(kpath);
        return (u64)res;
    }
    vfs__path_free(kpath);
    return (u64)-err_inval;
}
struct triesta_utimbuf
{
    i64 actime_;
    i64 modtime_;
};
u64 sys_utime_handler(u64 arg1, u64 arg2, u64 arg3)
{
    if ((arg3 & ~0x100ULL) != 0)
        return (u64)-err_inval;
    bool is_follow = ((arg3 & 0x100ULL) == 0);
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, is_follow, UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    u32 at = 0;
    u32 mt = 0;
    if (arg2)
    {
        struct triesta_utimbuf kt;
        if (uaccess__from_user(&kt, (const void *)arg2, sizeof(kt)) != 0)
        {
            vfs__path_free(kpath);
            return (u64)-err_fault;
        }
        at = (kt.actime_ <= 0) ? 0U : ((kt.actime_ > 0xFFFFFFFFLL) ? 0xFFFFFFFFU : (u32)kt.actime_);
        mt = (kt.modtime_ <= 0) ? 0U : ((kt.modtime_ > 0xFFFFFFFFLL) ? 0xFFFFFFFFU : (u32)kt.modtime_);
    }
    int res = vfs__utime_ex(kpath, at, mt, is_follow);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_pread_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_pio_args ka;
    if (!arg1 || uaccess__from_user(&ka, (const void *)arg1, sizeof(ka)) != 0)
        return (u64)-err_fault;
    if (ka.offset_ < 0)
        return (u64)-err_inval;
    if (ka.count_ > 16ULL * 1024ULL * 1024ULL)
        ka.count_ = 16ULL * 1024ULL * 1024ULL;
    struct vfs_node *node = vfs__get_fd(ka.fd_);
    if (!node)
        return (u64)-err_badf;
    if ((node->flags_ & 3) == O_WRONLY)
    {
        vfs__rel_node(node);
        return (u64)-err_badf;
    }
    if ((node->mode_ & 0170000U) == 0040000U)
    {
        vfs__rel_node(node);
        return (u64)-err_isdir;
    }
    if (ka.count_ == 0)
    {
        int sr = vfs__pread_node(node, (u8 *)&ka, 0, (u64)ka.offset_);
        vfs__rel_node(node);
        return (u64)sr;
    }
    if (!ka.buf_)
    {
        vfs__rel_node(node);
        return (u64)-err_fault;
    }
    u8 stack_buf[4096];
    int cap = (int)sizeof(stack_buf);
    u8 *big_buf = 0;
    if (ka.count_ > 4096ULL)
    {
        int want = (ka.count_ > 32768ULL) ? 32768 : (int)ka.count_;
        big_buf = (u8 *)malloc_kern((usize)want);
        if (big_buf)
            cap = want;
    }
    u8 *kbuf = big_buf ? big_buf : stack_buf;
    int count = (int)ka.count_;
    int total = 0;
    u64 ret_val = 0;
    while (total < count)
    {
        int chunk = count - total;
        if (chunk > cap)
            chunk = cap;
        int res = vfs__pread_node(node, kbuf, chunk, (u64)ka.offset_ + (u64)total);
        if (res < 0)
        {
            ret_val = total > 0 ? (u64)total : (u64)res;
            goto pread_done;
        }
        if (res == 0)
            break;
        if (uaccess__to_user((u8 *)ka.buf_ + total, kbuf, (u64)res) != 0)
        {
            ret_val = total > 0 ? (u64)total : (u64)-err_fault;
            goto pread_done;
        }
        total += res;
        if (res < chunk)
            break;
    }
    ret_val = (u64)total;
pread_done:
    if (big_buf)
        mfree_kern(big_buf);
    vfs__rel_node(node);
    return ret_val;
}
u64 sys_pwrite_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct sys_pio_args ka;
    if (!arg1 || uaccess__from_user(&ka, (const void *)arg1, sizeof(ka)) != 0)
        return (u64)-err_fault;
    if (ka.offset_ < 0)
        return (u64)-err_inval;
    if (ka.count_ > 16ULL * 1024ULL * 1024ULL)
        ka.count_ = 16ULL * 1024ULL * 1024ULL;
    struct vfs_node *node = vfs__get_fd(ka.fd_);
    if (!node)
        return (u64)-err_badf;
    if ((node->flags_ & (O_WRONLY | O_RDWR)) == 0)
    {
        vfs__rel_node(node);
        return (u64)-err_badf;
    }
    if (ka.count_ == 0)
    {
        int sw = vfs__pwrite_node(node, (const u8 *)&ka, 0, (u64)ka.offset_);
        vfs__rel_node(node);
        return (u64)sw;
    }
    if (!ka.buf_)
    {
        vfs__rel_node(node);
        return (u64)-err_fault;
    }
    u8 stack_buf[4096];
    int cap = (int)sizeof(stack_buf);
    u8 *big_buf = 0;
    if (ka.count_ > 4096ULL)
    {
        int want = (ka.count_ > 32768ULL) ? 32768 : (int)ka.count_;
        big_buf = (u8 *)malloc_kern((usize)want);
        if (big_buf)
            cap = want;
    }
    u8 *kbuf = big_buf ? big_buf : stack_buf;
    int count = (int)ka.count_;
    int total = 0;
    u64 ret_val = 0;
    while (total < count)
    {
        int chunk = count - total;
        if (chunk > cap)
            chunk = cap;
        if (uaccess__from_user(kbuf, (const u8 *)ka.buf_ + total, (u64)chunk) != 0)
        {
            ret_val = total > 0 ? (u64)total : (u64)-err_fault;
            goto pwrite_done;
        }
        int res = vfs__pwrite_node(node, kbuf, chunk, (u64)ka.offset_ + (u64)total);
        if (res < 0)
        {
            ret_val = total > 0 ? (u64)total : (u64)res;
            goto pwrite_done;
        }
        total += res;
        if (res < chunk)
            break;
    }
    ret_val = (u64)total;
pwrite_done:
    if (big_buf)
        mfree_kern(big_buf);
    vfs__rel_node(node);
    return ret_val;
}
u64 sys_lchown_handler(u64 arg1, u64 arg2, u64 arg3)
{
    char *kpath = 0;
    isize plen = io_copy_user_path(arg1, &kpath);
    if (plen < 0)
        return (u64)plen;
    int uerr = -err_acces;
    if (!is_io_unveil_ok(kpath, false, UNVEIL_WRITE, &uerr))
    {
        vfs__path_free(kpath);
        return (u64)uerr;
    }
    int res = vfs__lchown(kpath, (u32)arg2, (u32)arg3);
    vfs__path_free(kpath);
    return (u64)res;
}
u64 sys_fdpath_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int fd = (int)arg1;
    char *out = (char *)arg2;
    u64 out_sz = arg3;
    if (!out || out_sz == 0)
        return (u64)-err_inval;
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return (u64)-err_badf;
    if (!node->vfs_path_ || node->vfs_path_[0] == '\0')
    {
        vfs__rel_node(node);
        return (u64)-err_noent;
    }
    char *kpath = vfs__path_alloc();
    if (!kpath)
    {
        vfs__rel_node(node);
        return (u64)-err_nomem;
    }
    strncpy(kpath, node->vfs_path_, (usize)(VFS_PATH_MAX - 1));
    kpath[VFS_PATH_MAX - 1] = '\0';
    vfs__rel_node(node);
    if (cur_task && cur_task->root_dir_[0] &&
        !(cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] == '\0'))
    {
        usize clen = strlen(cur_task->root_dir_);
        if (strncmp(kpath, cur_task->root_dir_, clen) == 0 &&
            (kpath[clen] == '/' || kpath[clen] == '\0'))
        {
            if (kpath[clen] == '\0')
            {
                kpath[0] = '/';
                kpath[1] = '\0';
            }
            else
            {
                usize rlen = strlen(kpath + clen);
                memmove(kpath, kpath + clen, rlen + 1);
            }
        }
    }
    usize len = strlen(kpath);
    if (len + 1 > out_sz)
    {
        vfs__path_free(kpath);
        return (u64)-err_range;
    }
    int rc = uaccess__to_user(out, kpath, len + 1);
    vfs__path_free(kpath);
    return (rc != 0) ? (u64)-err_fault : (u64)len;
}

// end