// unistd_fd.c
// last updated: 20/12/2026
#include "unistd_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#define MAX_FD_PATH_SLOTS 256
#define FD_PATH_BUF_MAX 512
static volatile int fd_path_lock__ = 0;
static char fd_paths__[MAX_FD_PATH_SLOTS][FD_PATH_BUF_MAX];
static u8 fd_path_valid__[MAX_FD_PATH_SLOTS];
static inline void lock_fd_paths(void)
{
    while (__sync_lock_test_and_set(&fd_path_lock__, 1) != 0)
    {
    }
}
static inline void unlock_fd_paths(void)
{
    __sync_lock_release(&fd_path_lock__);
}
void __libc_fd_path_atfork_prepare(void)
{
    lock_fd_paths();
}
void __libc_fd_path_atfork_parent(void)
{
    unlock_fd_paths();
}
void __libc_fd_path_atfork_child(void)
{
    __atomic_store_n(&fd_path_lock__, 0, __ATOMIC_RELAXED);
}
static bool is_abs_or_drive_path(const char *path)
{
    if (!path || !path[0])
        return false;
    if (path[0] == '/' || path[0] == '\\')
        return true;
    bool is_alpha = (path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z');
    if (is_alpha && path[1] == ':')
        return true;
    if (path[0] == '_')
    {
        int i = 1;
        while (path[i] >= '0' && path[i] <= '9' && i < 10)
            i++;
        bool is_tier_alpha = (path[i] >= 'A' && path[i] <= 'Z') || (path[i] >= 'a' && path[i] <= 'z');
        return i > 1 && is_tier_alpha && path[i + 1] == ':';
    }
    return false;
}
static int join_base_and_rel(const char *base, const char *rel, char *out_buf, usize out_sz)
{
    if (!base || !rel || !out_buf || out_sz == 0)
        return -EINVAL;
    usize blen = strlen(base);
    if (strcmp(rel, ".") == 0)
    {
        if (blen >= out_sz)
            return -ENAMETOOLONG;
        memcpy(out_buf, base, blen + 1);
        return 0;
    }
    usize rlen = strlen(rel);
    bool has_sep = (blen > 0 && (base[blen - 1] == '/' || base[blen - 1] == '\\'));
    usize needed = blen + (has_sep ? 0 : 1) + rlen + 1;
    if (needed > out_sz)
        return -ENAMETOOLONG;
    memcpy(out_buf, base, blen);
    usize pos = blen;
    if (!has_sep)
        out_buf[pos++] = '/';
    memcpy(out_buf + pos, rel, rlen + 1);
    return 0;
}
static void track_fd_open_path(int fd, const char *path)
{
    if (fd < 0 || fd >= MAX_FD_PATH_SLOTS || !path || !path[0])
        return;
    int saved_err = errno;
    char resolved[FD_PATH_BUF_MAX];
    bool ok = false;
    if (realpath(path, resolved))
    {
        ok = true;
    }
    else if (is_abs_or_drive_path(path))
    {
        usize plen = strlen(path);
        if (plen < sizeof(resolved))
        {
            memcpy(resolved, path, plen + 1);
            ok = true;
        }
    }
    else
    {
        char cwd[FD_PATH_BUF_MAX];
        if (getcwd(cwd, (int)sizeof(cwd)) && join_base_and_rel(cwd, path, resolved, sizeof(resolved)) == 0)
            ok = true;
    }
    errno = saved_err;
    lock_fd_paths();
    if (ok)
    {
        memcpy(fd_paths__[fd], resolved, strlen(resolved) + 1);
        fd_path_valid__[fd] = 1;
    }
    else
    {
        fd_path_valid__[fd] = 0;
    }
    unlock_fd_paths();
}
static void track_fd_dup(int oldfd, int newfd)
{
    if (newfd < 0 || newfd >= MAX_FD_PATH_SLOTS || oldfd == newfd)
        return;
    lock_fd_paths();
    if (oldfd >= 0 && oldfd < MAX_FD_PATH_SLOTS && fd_path_valid__[oldfd])
    {
        memcpy(fd_paths__[newfd], fd_paths__[oldfd], FD_PATH_BUF_MAX);
        fd_path_valid__[newfd] = 1;
    }
    else
    {
        fd_path_valid__[newfd] = 0;
    }
    unlock_fd_paths();
}
static void track_fd_close(int fd)
{
    if (fd < 0 || fd >= MAX_FD_PATH_SLOTS)
        return;
    lock_fd_paths();
    fd_path_valid__[fd] = 0;
    fd_paths__[fd][0] = '\0';
    unlock_fd_paths();
}
bool __fd_fetch_path(int fd, char *out_buf, usize out_sz)
{
    if (fd < 0 || fd >= MAX_FD_PATH_SLOTS || !out_buf || out_sz == 0)
        return false;
    lock_fd_paths();
    bool ok = false;
    if (fd_path_valid__[fd])
    {
        usize len = strlen(fd_paths__[fd]);
        if (len < out_sz)
        {
            memcpy(out_buf, fd_paths__[fd], len + 1);
            ok = true;
        }
    }
    unlock_fd_paths();
    return ok;
}
int __resolve_at_path(int dirfd, const char *pathname, char *out_buf, usize out_sz)
{
    if (!pathname || !out_buf || out_sz == 0)
    {
        errno = EFAULT;
        return -1;
    }
    if (pathname[0] == '\0')
    {
        errno = ENOENT;
        return -1;
    }
    if (is_abs_or_drive_path(pathname) || dirfd == AT_FDCWD)
    {
        usize len = strlen(pathname);
        if (len >= out_sz)
        {
            errno = ENAMETOOLONG;
            return -1;
        }
        memcpy(out_buf, pathname, len + 1);
        return 0;
    }
    if (dirfd < 0 || dirfd >= MAX_FD_PATH_SLOTS)
    {
        errno = EBADF;
        return -1;
    }
    struct stat st;
    if (fstat(dirfd, &st) != 0)
        return -1;
    if (!st.is_dir)
    {
        errno = ENOTDIR;
        return -1;
    }
    char base[FD_PATH_BUF_MAX];
    if (!__fd_fetch_path(dirfd, base, sizeof(base)))
    {
        errno = ENOSYS;
        return -1;
    }
    int rc = join_base_and_rel(base, pathname, out_buf, out_sz);
    if (rc < 0)
    {
        errno = -rc;
        return -1;
    }
    return 0;
}
void __fill_stat_from_kstat(struct stat *out_st, const struct __triesta_kstat *kst, bool should_fill_ts, bool should_fill_rdev)
{
    out_st->st_size = (off_t)kst->size_;
    out_st->is_dir = kst->is_dir_;
    out_st->st_mode = kst->mode_;
    out_st->st_uid = kst->uid_;
    out_st->st_gid = kst->gid_;
    out_st->st_mtime = (time_t)kst->mtime_;
    out_st->st_dev = (dev_t)kst->st_dev_;
    out_st->st_ino = (ino_t)kst->st_ino_;
    out_st->st_nlink = (nlink_t)kst->st_nlink_;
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
    if (should_fill_rdev)
        out_st->st_rdev = 0;
}
static int run_fstat(int fd, struct stat *out_st, bool should_fill_ts, bool should_fill_rdev)
{
    if (!out_st)
        return (int)__syscall_ret(syscall2(SYS_FSTAT, (i64)fd, 0));
    struct __triesta_kstat kst;
    int ret = (int)__syscall_ret(syscall2(SYS_FSTAT, (i64)fd, (i64)&kst));
    if (ret == 0)
        __fill_stat_from_kstat(out_st, &kst, should_fill_ts, should_fill_rdev);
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
    }
    int fd = (int)__syscall_ret(syscall3(SYS_OPEN, (i64)path, flags, mode));
    if (fd >= 0)
        track_fd_open_path(fd, path);
    return fd;
}
int openat(int dirfd, const char *pathname, int flags, ...)
{
    int mode = 0644;
    if (flags & O_CREAT)
    {
        __builtin_va_list va;
        __builtin_va_start(va, flags);
        mode = __builtin_va_arg(va, int);
        __builtin_va_end(va);
    }
    char resolved[FD_PATH_BUF_MAX];
    if (__resolve_at_path(dirfd, pathname, resolved, sizeof(resolved)) < 0)
        return -1;
    return open(resolved, flags, mode);
}
int fchdir(int fd)
{
    if (fd < 0 || fd >= MAX_FD_PATH_SLOTS)
    {
        errno = EBADF;
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0)
        return -1;
    if (!st.is_dir)
    {
        errno = ENOTDIR;
        return -1;
    }
    char path[FD_PATH_BUF_MAX];
    if (!__fd_fetch_path(fd, path, sizeof(path)))
    {
        errno = ENOSYS;
        return -1;
    }
    return chdir(path);
}
int close(int fd)
{
    int rc = (int)__syscall_ret(syscall1(SYS_CLOSE, (i64)fd));
    if (rc == 0)
        track_fd_close(fd);
    return rc;
}
int dup(int oldfd)
{
    int newfd = (int)__syscall_ret(syscall1(SYS_DUP, (i64)oldfd));
    if (newfd >= 0)
        track_fd_dup(oldfd, newfd);
    return newfd;
}
int dup2(int oldfd, int newfd)
{
    int rc = (int)__syscall_ret(syscall2(SYS_DUP2, (i64)oldfd, (i64)newfd));
    if (rc >= 0 && oldfd != newfd)
        track_fd_dup(oldfd, newfd);
    return rc;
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
    return run_fstat(fd, st, false, false);
}
int __fstat_ts(int fd, struct stat *st)
{
    return run_fstat(fd, st, true, false);
}
int __fstat_ts2(int fd, struct stat *st)
{
    return run_fstat(fd, st, true, true);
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
    int rc = (int)__syscall_ret(syscall3(SYS_FCNTL, (i64)fd, (i64)cmd, arg));
    if (rc >= 0 && (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC))
        track_fd_dup(fd, rc);
    return rc;
}
int ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    return (int)__syscall_ret(syscall3(SYS_IOCTL, (i64)fd, (i64)request, (i64)arg));
}
int isatty(int fd)
{
    return (int)syscall1(SYS_ISATTY, (i64)fd);
}
int ttyname_r(int fd, char *buf, size_t buflen)
{
    if (!buf || buflen == 0)
    {
        errno = EINVAL;
        return EINVAL;
    }
    if (!isatty(fd))
    {
        errno = ENOTTY;
        return ENOTTY;
    }
    unsigned int ptn = 0;
    int saved_err = errno;
    char tmp[32];
    usize len = 0;
    if (ioctl(fd, TIOCGPTN, &ptn) == 0)
    {
        memcpy(tmp, "/dev/pts/", 9);
        len = 9;
        char rev[12];
        usize rlen = 0;
        do
        {
            rev[rlen++] = (char)('0' + (ptn % 10U));
            ptn /= 10U;
        } while (ptn > 0 && rlen < sizeof(rev));
        while (rlen > 0)
            tmp[len++] = rev[--rlen];
        tmp[len] = '\0';
    }
    else
    {
        memcpy(tmp, "/dev/console", 13);
        len = 12;
    }
    errno = saved_err;
    if (buflen < len + 1)
    {
        errno = ERANGE;
        return ERANGE;
    }
    memcpy(buf, tmp, len + 1);
    return 0;
}
char *ttyname(int fd)
{
    static char tty_buf__[32];
    if (ttyname_r(fd, tty_buf__, sizeof(tty_buf__)) != 0)
        return NULL;
    return tty_buf__;
}
int fsync(int fd)
{
    struct stat st;
    if (fstat(fd, &st) != 0)
        return -1;
    syscall0(SYS_SYNC);
    return 0;
}
int fdatasync(int fd)
{
    return fsync(fd);
}
int flock(int fd, int operation)
{
    return (int)__syscall_ret(syscall2(SYS_FLOCK, (i64)fd, (i64)operation));
}
ssize_t pread(int fd, void *buf, size_t count, off_t offset)
{
    off_t cur = lseek(fd, 0, SEEK_CUR);
    if (cur < 0)
        return -1;
    if (lseek(fd, offset, SEEK_SET) < 0)
        return -1;
    ssize_t n = read(fd, buf, count);
    int saved = errno;
    lseek(fd, cur, SEEK_SET);
    errno = saved;
    return n;
}
ssize_t pwrite(int fd, const void *buf, size_t count, off_t offset)
{
    off_t cur = lseek(fd, 0, SEEK_CUR);
    if (cur < 0)
        return -1;
    if (lseek(fd, offset, SEEK_SET) < 0)
        return -1;
    ssize_t n = write(fd, buf, count);
    int saved = errno;
    lseek(fd, cur, SEEK_SET);
    errno = saved;
    return n;
}

// end