// unistd_fs.c
// last updated: 27/12/2026
#include "unistd_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/syscall.h>
static int run_stat(int sys_num, const char *path, struct stat *out_st, bool should_fill_ts, bool should_fill_rdev)
{
    if (!out_st)
        return (int)__syscall_ret(syscall2(sys_num, (i64)path, 0));
    struct __triesta_kstat kst;
    int ret = (int)__syscall_ret(syscall2(sys_num, (i64)path, (i64)&kst));
    if (ret == 0)
        __fill_stat_from_kstat(out_st, &kst, should_fill_ts, should_fill_rdev);
    return ret;
}
int chdir(const char *path)
{
    return (int)__syscall_ret(syscall2(SYS_CHDIR, (u64)path, 0));
}
static char *run_getcwd(char *buf, int size, int win_mode)
{
    if (buf)
    {
        if (size <= 0)
        {
            errno = EINVAL;
            return 0;
        }
        if ((i64)__syscall_ret(syscall3(SYS_GETCWD, (i64)buf, size, win_mode)) == 0)
            return buf;
        return 0;
    }
    if (size > 0)
    {
        char *out = (char *)malloc((size_t)size);
        if (!out)
        {
            errno = ENOMEM;
            return 0;
        }
        if ((i64)__syscall_ret(syscall3(SYS_GETCWD, (i64)out, size, win_mode)) == 0)
            return out;
        free(out);
        return 0;
    }
    int cap = 256;
    while (cap <= PATH_MAX)
    {
        char *out = (char *)malloc((size_t)cap);
        if (!out)
        {
            errno = ENOMEM;
            return 0;
        }
        if ((i64)__syscall_ret(syscall3(SYS_GETCWD, (i64)out, cap, win_mode)) == 0)
            return out;
        int saved = errno;
        free(out);
        if (saved != ERANGE || cap >= PATH_MAX)
        {
            errno = saved;
            return 0;
        }
        cap *= 2;
        if (cap > PATH_MAX)
            cap = PATH_MAX;
    }
    errno = ENAMETOOLONG;
    return 0;
}
char *getcwd(char *buf, int size)
{
    return run_getcwd(buf, size, 0);
}
char *__triesta_getcwd_win(char *buf, int size)
{
    return run_getcwd(buf, size, 1);
}
int chroot(const char *path)
{
    return (int)__syscall_ret(syscall1(SYS_CHROOT, (i64)path));
}
static int run_fstatat(int dirfd, const char *pathname, struct stat *out_st, int flags, bool should_fill_ts, bool should_fill_rdev)
{
    if (!pathname)
    {
        errno = EFAULT;
        return -1;
    }
    if ((flags & AT_EMPTY_PATH) && pathname[0] == '\0')
    {
        if (should_fill_rdev)
            return __fstat_ts2(dirfd, out_st);
        return should_fill_ts ? __fstat_ts(dirfd, out_st) : fstat(dirfd, out_st);
    }
    char resolved[PATH_MAX];
    if (__resolve_at_path(dirfd, pathname, resolved, sizeof(resolved)) < 0)
        return -1;
    int sys_num = (flags & AT_SYMLINK_NOFOLLOW) ? SYS_LSTAT : SYS_STAT;
    return run_stat(sys_num, resolved, out_st, should_fill_ts, should_fill_rdev);
}
int fstatat(int dirfd, const char *pathname, struct stat *buf, int flags)
{
    return run_fstatat(dirfd, pathname, buf, flags, false, false);
}
int __fstatat_ts(int dirfd, const char *pathname, struct stat *buf, int flags)
{
    return run_fstatat(dirfd, pathname, buf, flags, true, false);
}
int __fstatat_ts2(int dirfd, const char *pathname, struct stat *buf, int flags)
{
    return run_fstatat(dirfd, pathname, buf, flags, true, true);
}
int mkdir(const char *path, mode_t mode)
{
    return (int)__syscall_ret(syscall2(SYS_MKDIR, (i64)path, (i64)(mode & 0777U)));
}
int mkdirat(int dirfd, const char *pathname, mode_t mode)
{
    char resolved[PATH_MAX];
    if (__resolve_at_path(dirfd, pathname, resolved, sizeof(resolved)) < 0)
        return -1;
    return mkdir(resolved, mode);
}
int rmdir(const char *path)
{
    return (int)__syscall_ret(syscall1(SYS_RMDIR, (i64)path));
}
int ftruncate(int fd, unsigned long long length)
{
    return (int)__syscall_ret(syscall2(SYS_FTRUNCATE, (i64)fd, (i64)length));
}
void sync(void)
{
    syscall0(SYS_SYNC);
}
int unlink(const char *path)
{
    return (int)__syscall_ret(syscall1(SYS_UNLINK, (i64)path));
}
int unlinkat(int dirfd, const char *pathname, int flags)
{
    char resolved[PATH_MAX];
    if (__resolve_at_path(dirfd, pathname, resolved, sizeof(resolved)) < 0)
        return -1;
    if (flags & AT_REMOVEDIR)
        return rmdir(resolved);
    return unlink(resolved);
}
int linkat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags)
{
    (void)flags;
    char old_res[PATH_MAX];
    char new_res[PATH_MAX];
    if (__resolve_at_path(olddirfd, oldpath, old_res, sizeof(old_res)) < 0)
        return -1;
    if (__resolve_at_path(newdirfd, newpath, new_res, sizeof(new_res)) < 0)
        return -1;
    return link(old_res, new_res);
}
int symlinkat(const char *target, int newdirfd, const char *linkpath)
{
    char new_res[PATH_MAX];
    if (__resolve_at_path(newdirfd, linkpath, new_res, sizeof(new_res)) < 0)
        return -1;
    return symlink(target, new_res);
}
int rename(const char *old_path, const char *new_path)
{
    return (int)__syscall_ret(syscall2(SYS_RENAME, (i64)old_path, (i64)new_path));
}
int stat(const char *path, struct stat *st)
{
    return run_stat(SYS_STAT, path, st, false, false);
}
int __stat_ts(const char *path, struct stat *st)
{
    return run_stat(SYS_STAT, path, st, true, false);
}
int __stat_ts2(const char *path, struct stat *st)
{
    return run_stat(SYS_STAT, path, st, true, true);
}
int lstat(const char *path, struct stat *buf)
{
    return run_stat(SYS_LSTAT, path, buf, false, false);
}
int __lstat_ts(const char *path, struct stat *buf)
{
    return run_stat(SYS_LSTAT, path, buf, true, false);
}
int __lstat_ts2(const char *path, struct stat *buf)
{
    return run_stat(SYS_LSTAT, path, buf, true, true);
}
int triesta_readdir(const char *path, struct tin_dirent *entries, int max_entries)
{
    return (int)__syscall_ret(syscall3(SYS_READDIR, (i64)path, (i64)entries, max_entries));
}
int triesta_readdir_off(const char *path, unsigned long long offset, struct tin_dirent *entries, int max_entries)
{
    struct sys_readdir_off_args args;
    args.path_ = path;
    args.entries_ = entries;
    args.max_entries_ = (unsigned long long)(max_entries > 0 ? max_entries : 0);
    args.offset_ = offset;
    return (int)__syscall_ret(syscall1(SYS_READDIR_OFF, (i64)&args));
}
mode_t umask(mode_t mask)
{
    return (mode_t)syscall1(SYS_UMASK, (i64)(mask & 0777U));
}
int chmod(const char *path, mode_t mode)
{
    return (int)__syscall_ret(syscall2(SYS_CHMOD, (i64)path, (i64)mode));
}
int fchmod(int fd, mode_t mode)
{
    return (int)__syscall_ret(syscall2(SYS_FCHMOD, (i64)fd, (i64)mode));
}
int getflags(const char *path, unsigned int *out_flags)
{
    return (int)__syscall_ret(syscall3(SYS_CHFLAGS, (i64)path, 0, (i64)out_flags));
}
int setflags(const char *path, unsigned int flags)
{
    return (int)__syscall_ret(syscall3(SYS_CHFLAGS, (i64)path, 1, (i64)flags));
}
int chown(const char *path, uid_t owner, gid_t group)
{
    return (int)__syscall_ret(syscall3(SYS_CHOWN, (i64)path, (i64)owner, (i64)group));
}
int lchown(const char *path, uid_t owner, gid_t group)
{
    return (int)__syscall_ret(syscall3(SYS_LCHOWN, (i64)path, (i64)owner, (i64)group));
}
int fchown(int fd, uid_t owner, gid_t group)
{
    return (int)__syscall_ret(syscall3(SYS_FCHOWN, (i64)fd, (i64)owner, (i64)group));
}
int access(const char *pathname, int mode)
{
    return (int)__syscall_ret(syscall2(SYS_ACCESS, (i64)pathname, (i64)mode));
}
int link(const char *oldpath, const char *newpath)
{
    return (int)__syscall_ret(syscall2(SYS_LINK, (i64)oldpath, (i64)newpath));
}
int symlink(const char *target, const char *linkpath)
{
    return (int)__syscall_ret(syscall2(SYS_SYMLINK, (i64)target, (i64)linkpath));
}
ssize_t readlink(const char *pathname, char *buf, size_t bufsiz)
{
    return (ssize_t)__syscall_ret(syscall3(SYS_READLINK, (i64)pathname, (i64)buf, (i64)bufsiz));
}
int truncate(const char *path, off_t length)
{
    if (!path)
    {
        errno = EFAULT;
        return -1;
    }
    if (length < 0)
    {
        errno = EINVAL;
        return -1;
    }
    int fd = open(path, O_WRONLY);
    if (fd < 0)
        return -1;
    int rc = ftruncate(fd, (unsigned long long)length);
    int saved = errno;
    close(fd);
    errno = saved;
    return rc;
}
int mkfifo(const char *path, mode_t mode)
{
    (void)mode;
    if (!path)
    {
        errno = EFAULT;
        return -1;
    }
    errno = ENOSYS;
    return -1;
}
int mknod(const char *path, mode_t mode, dev_t dev)
{
    (void)mode;
    (void)dev;
    if (!path)
    {
        errno = EFAULT;
        return -1;
    }
    errno = ENOSYS;
    return -1;
}

// end