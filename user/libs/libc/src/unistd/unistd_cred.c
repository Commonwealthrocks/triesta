// unistd_cred.c
// last updated: 26/12/2026
#include "unistd_internal.h"
#include <errno.h>
#include <string.h>
#include <sys/syscall.h>
uid_t getuid(void)
{
    return (uid_t)syscall0(SYS_GETUID);
}
uid_t geteuid(void)
{
    return (uid_t)syscall0(SYS_GETEUID);
}
int setuid(uid_t uid)
{
    return (int)__syscall_ret(syscall1(SYS_SETUID, (i64)(int)uid));
}
gid_t getgid(void)
{
    return (gid_t)syscall0(SYS_GETGID);
}
gid_t getegid(void)
{
    return (gid_t)syscall0(SYS_GETEGID);
}
int setgid(gid_t gid)
{
    return (int)__syscall_ret(syscall1(SYS_SETGID, (i64)(int)gid));
}
int setresuid(uid_t ruid, uid_t euid, uid_t suid)
{
    return (int)__syscall_ret(syscall3(SYS_SETRESUID, (i64)(int)ruid, (i64)(int)euid, (i64)(int)suid));
}
int setresgid(gid_t rgid, gid_t egid, gid_t sgid)
{
    return (int)__syscall_ret(syscall3(SYS_SETRESGID, (i64)(int)rgid, (i64)(int)egid, (i64)(int)sgid));
}
int seteuid(uid_t euid)
{
    return setresuid((uid_t)-1, euid, (uid_t)-1);
}
int setegid(gid_t egid)
{
    return setresgid((gid_t)-1, egid, (gid_t)-1);
}
int setreuid(uid_t ruid, uid_t euid)
{
    return setresuid(ruid, euid, (uid_t)-1);
}
int setregid(gid_t rgid, gid_t egid)
{
    return setresgid(rgid, egid, (gid_t)-1);
}
int getgroups(int size, gid_t list[])
{
    return (int)__syscall_ret(syscall2(SYS_GETGROUPS, (i64)size, (i64)list));
}
int setgroups(size_t size, const gid_t *list)
{
    return (int)__syscall_ret(syscall2(SYS_SETGROUPS, (i64)size, (i64)list));
}
pid_t setsid(void)
{
    return (pid_t)__syscall_ret(syscall0(SYS_SETSID));
}
pid_t getpgrp(void)
{
    return (pid_t)syscall0(SYS_GETPGRP);
}
int setpgid(pid_t pid, pid_t pgid)
{
    return (int)__syscall_ret(syscall2(SYS_SETPGID, (i64)pid, (i64)pgid));
}
pid_t getpgid(pid_t pid)
{
    return (pid_t)__syscall_ret(syscall1(SYS_GETPGID, (i64)pid));
}
int tcsetpgrp(int fd, pid_t pgrp)
{
    int p = (int)pgrp;
    return ioctl(fd, 0x5410, &p); // TIOCSPGRP
}
pid_t tcgetpgrp(int fd)
{
    int p = 0;
    if (ioctl(fd, 0x540F, &p) < 0)
        return (pid_t)-1;
    return (pid_t)p;
}
int setuser(int uid, const char *username)
{
    return (int)__syscall_ret(syscall3(SYS_SETUID, (i64)uid, (i64)username, 0x55534552LL));
}
int getusername(char *buf, int size)
{
    i64 r = syscall2(SYS_GETUSER, (i64)buf, (i64)size);
    if (r < 0)
    {
        errno = (int)(-r);
        return -1;
    }
    return 0;
}
char *getlogin(void)
{
    static char login_buf__[64];
    if (getusername(login_buf__, (int)sizeof(login_buf__)) == 0 && login_buf__[0])
        return login_buf__;
    return 0;
}
int getlogin_r(char *buf, size_t bufsize)
{
    if (!buf || bufsize == 0)
        return ERANGE;
    char tmp[64];
    if (getusername(tmp, (int)sizeof(tmp)) != 0 || !tmp[0])
        return ENOENT;
    size_t len = strlen(tmp);
    if (len + 1 > bufsize)
        return ERANGE;
    memcpy(buf, tmp, len + 1);
    return 0;
}
char *crypt(const char *phrase, const char *setting)
{
    (void)phrase;
    (void)setting;
    errno = ENOSYS;
    return (char *)0;
}

// end