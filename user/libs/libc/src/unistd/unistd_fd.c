// unistd_fd.c
// last updated: 17/11/2026
#include "unistd_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/uio.h>
extern int _socket_close(int sockfd);
void __fill_stat_from_kstat(struct stat *out_st, const struct __triesta_kstat *kst, bool should_fill_ts)
{
    out_st->st_size = (off_t)kst->size_;
    out_st->is_dir = kst->is_dir_;
    out_st->st_mode = kst->mode_;
    out_st->st_uid = kst->uid_;
    out_st->st_gid = kst->gid_;
    out_st->st_mtime = (time_t)kst->mtime_;
    out_st->st_dev = (dev_t)kst->st_dev_;
    out_st->st_ino = (ino_t)kst->st_ino_;
    out_st->st_nlink = (nlink_t)1;
    out_st->st_atime = (time_t)kst->mtime_;
    out_st->st_ctime = (time_t)kst->mtime_;
    out_st->st_blksize = (blksize_t)4096;
    out_st->st_blocks = (blkcnt_t)((kst->size_ + 511U) / 512U);
    if (should_fill_ts)
    {
        out_st->st_atim.tv_sec = (time_t)kst->mtime_;
        out_st->st_atim.tv_nsec = 0;
        out_st->st_mtim.tv_sec = (time_t)kst->mtime_;
        out_st->st_mtim.tv_nsec = 0;
        out_st->st_ctim.tv_sec = (time_t)kst->mtime_;
        out_st->st_ctim.tv_nsec = 0;
    }
}
static int run_fstat(int fd, struct stat *out_st, bool should_fill_ts)
{
    if (!out_st)
        return (int)__syscall_ret(syscall2(SYS_FSTAT, (i64)fd, 0));
    struct __triesta_kstat kst;
    int ret = (int)__syscall_ret(syscall2(SYS_FSTAT, (i64)fd, (i64)&kst));
    if (ret == 0)
        __fill_stat_from_kstat(out_st, &kst, should_fill_ts);
    return ret;
}
ssize_t read(int fd, void *buf, size_t count)
{
    return (ssize_t)__syscall_ret(syscall3(SYS_READ, fd, (i64)buf, (i64)count));
}
ssize_t write(int fd, const void *buf, size_t count)
{
    return (ssize_t)__syscall_ret(syscall3(SYS_WRITE, fd, (i64)buf, (i64)count));
}
ssize_t readv(int fd, const struct iovec *iov, int iovcnt)
{
    ssize_t total = 0;
    for (int i = 0; i < iovcnt; i++)
    {
        if (iov[i].iov_len == 0)
            continue;
        ssize_t n = read(fd, iov[i].iov_base, iov[i].iov_len);
        if (n < 0)
            return total > 0 ? total : -1;
        total += n;
        if ((usize)n < iov[i].iov_len)
            break;
    }
    return total;
}
ssize_t writev(int fd, const struct iovec *iov, int iovcnt)
{
    ssize_t total = 0;
    for (int i = 0; i < iovcnt; i++)
    {
        if (iov[i].iov_len == 0)
            continue;
        ssize_t n = write(fd, iov[i].iov_base, iov[i].iov_len);
        if (n < 0)
            return total > 0 ? total : -1;
        total += n;
        if ((usize)n < iov[i].iov_len)
            break;
    }
    return total;
}
int open(const char *path, int flags, ...)
{
    int mode = 0644;
    if (flags & 0x0040)
    {
        __builtin_va_list va;
        __builtin_va_start(va, flags);
        mode = __builtin_va_arg(va, int);
        __builtin_va_end(va);
        if ((mode & 0777) == 0)
            mode = 0644;
    }
    return (int)__syscall_ret(syscall3(SYS_OPEN, (i64)path, flags, mode));
}
int close(int fd)
{
    if (fd >= 1000)
        return _socket_close(fd);
    return (int)__syscall_ret(syscall1(SYS_CLOSE, (i64)fd));
}
int dup(int oldfd)
{
    return (int)__syscall_ret(syscall1(SYS_DUP, (i64)oldfd));
}
int dup2(int oldfd, int newfd)
{
    return (int)__syscall_ret(syscall2(SYS_DUP2, (i64)oldfd, (i64)newfd));
}
int dup3(int oldfd, int newfd, int flags)
{
    if (oldfd == newfd)
    {
        errno = EINVAL;
        return -1;
    }
    int r = dup2(oldfd, newfd);
    if (r >= 0 && (flags & O_CLOEXEC))
        fcntl(r, F_SETFD, FD_CLOEXEC);
    return r;
}
int pipe(int fds[2])
{
    return (int)__syscall_ret(syscall1(SYS_PIPE, (i64)fds));
}
int pipe2(int pipefd[2], int flags)
{
    if (pipe(pipefd) < 0)
        return -1;
    if (flags & O_CLOEXEC)
    {
        fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
        fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);
    }
    if (flags & O_NONBLOCK)
    {
        fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
        fcntl(pipefd[1], F_SETFL, O_NONBLOCK);
    }
    return 0;
}
long long lseek(int fd, long long offset, int whence)
{
    return __syscall_ret(syscall3(SYS_LSEEK, (i64)fd, offset, (i64)whence));
}
int fstat(int fd, struct stat *st)
{
    return run_fstat(fd, st, false);
}
int __fstat_ts(int fd, struct stat *st)
{
    return run_fstat(fd, st, true);
}
int fcntl(int fd, int cmd, ...)
{
    i64 arg = 0;
    if (cmd == F_DUPFD || cmd == F_SETFD || cmd == F_SETFL || cmd == F_DUPFD_CLOEXEC || cmd == F_GETLK || cmd == F_SETLK || cmd == F_SETLKW)
    {
        __builtin_va_list va;
        __builtin_va_start(va, cmd);
        arg = __builtin_va_arg(va, i64);
        __builtin_va_end(va);
    }
    if (cmd == F_GETLK)
    {
        struct flock *fl = (struct flock *)(uintptr_t)arg;
        if (!fl)
        {
            errno = EINVAL;
            return -1;
        }
        fl->l_type = F_UNLCK;
        return 0;
    }
    if (cmd == F_SETLK || cmd == F_SETLKW)
    {
        if (!arg)
        {
            errno = EINVAL;
            return -1;
        }
        return 0;
    }
    return (int)__syscall_ret(syscall3(SYS_FCNTL, (i64)fd, (i64)cmd, arg));
}
int ioctl(int fd, unsigned long request, void *arg)
{
    return (int)syscall3(SYS_IOCTL, (i64)fd, (i64)request, (i64)arg);
}
int isatty(int fd)
{
    return (int)syscall1(SYS_ISATTY, (i64)fd);
}
int ttyname_r(int fd, char *buf, size_t buflen)
{
    if (!buf || buflen < 9)
    {
        errno = ERANGE;
        return ERANGE;
    }
    if (!isatty(fd))
    {
        errno = ENOTTY;
        return ENOTTY;
    }
    memcpy(buf, "/dev/tty", 9);
    return 0;
}
char *ttyname(int fd)
{
    static char tty_buf__[16];
    if (ttyname_r(fd, tty_buf__, sizeof(tty_buf__)) != 0)
        return NULL;
    return tty_buf__;
}
int fsync(int fd)
{
    if (fd < 0)
    {
        errno = EBADF;
        return -1;
    }
    syscall0(SYS_SYNC);
    return 0;
}

// end