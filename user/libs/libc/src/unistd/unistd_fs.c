// unistd_fs.c
// last updated: 20/11/2026
#include "unistd_internal.h"
#include <errno.h>
#include <sys/syscall.h>
static int run_stat(int sys_num, const char *path, struct stat *out_st, bool should_fill_ts)
{
    if (!out_st)
        return (int)__syscall_ret(syscall2(sys_num, (i64)path, 0));
    struct __triesta_kstat kst;
    int ret = (int)__syscall_ret(syscall2(sys_num, (i64)path, (i64)&kst));
    if (ret == 0)
        __fill_stat_from_kstat(out_st, &kst, should_fill_ts);
    return ret;
}
int chdir(const char *path)
{
    return (int)__syscall_ret(syscall2(SYS_CHDIR, (u64)path, 0));
}
char *getcwd(char *buf, int size)
{
    if (syscall2(SYS_GETCWD, (i64)buf, size) == 0)
        return buf;
    return 0;
}
int chroot(const char *path)
{
    return (int)__syscall_ret(syscall1(SYS_CHROOT, (i64)path));
}
int mkdir(const char *path, mode_t mode)
{
    return (int)__syscall_ret(syscall2(SYS_MKDIR, (i64)path, (i64)(mode & 0777U)));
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
int rename(const char *old_path, const char *new_path)
{
    return (int)__syscall_ret(syscall2(SYS_RENAME, (i64)old_path, (i64)new_path));
}
int stat(const char *path, struct stat *st)
{
    return run_stat(SYS_STAT, path, st, false);
}
int __stat_ts(const char *path, struct stat *st)
{
    return run_stat(SYS_STAT, path, st, true);
}
int lstat(const char *path, struct stat *buf)
{
    return run_stat(SYS_LSTAT, path, buf, false);
}
int __lstat_ts(const char *path, struct stat *buf)
{
    return run_stat(SYS_LSTAT, path, buf, true);
}
int triesta_readdir(const char *path, struct tin_dirent *entries, int max_entries)
{
    return (int)__syscall_ret(syscall3(SYS_READDIR, (i64)path, (i64)entries, max_entries));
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

// end