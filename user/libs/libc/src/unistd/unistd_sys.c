// unistd_sys.c
// last updated: 26/12/2026
#include "unistd_internal.h"
#include <errno.h>
#include <string.h>
#include <sys/random.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
unsigned long long uptime(void)
{
    return syscall0(SYS_TIME);
}
void sysinfo(unsigned int *info)
{
    syscall3(SYS_SYSINFO, (u64)info, 0, 0);
}
int getargs(char *buf, int size)
{
    return (int)syscall2(SYS_GETARGS, (i64)buf, size);
}
ssize_t getrandom(void *buf, size_t buflen, unsigned int flags)
{
    i64 res = syscall3(SYS_GETRANDOM, (i64)buf, (i64)buflen, (i64)flags);
    if (res < 0)
    {
        errno = (int)(-res);
        return -1;
    }
    return (ssize_t)res;
}
int getentropy(void *buf, size_t len)
{
    if (len > 256)
    {
        errno = EIO;
        return -1;
    }
    usize got = 0;
    while (got < len)
    {
        ssize_t r = getrandom((char *)buf + got, len - got, 0);
        if (r <= 0)
            return -1;
        got += (usize)r;
    }
    return 0;
}
int getmac(unsigned char *mac_out)
{
    return (int)syscall3(SYS_NETINFO, (i64)mac_out, 0, 0);
}
int gethostname(char *name, size_t len)
{
    if (!name || len == 0)
    {
        errno = EINVAL;
        return -1;
    }
    const char *host = "triesta";
    usize hlen = strlen(host);
    if (hlen + 1 > len)
    {
        memcpy(name, host, len - 1);
        name[len - 1] = '\0';
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(name, host, hlen + 1);
    return 0;
}
int uname(struct utsname *buf)
{
    return (int)__syscall_ret(syscall1(SYS_UNAME, (i64)buf));
}
long sysconf(int name)
{
    switch (name)
    {
    case _SC_PAGESIZE:
        return 4096L;
    case _SC_OPEN_MAX:
        return 1024L;
    case _SC_ARG_MAX:
        return 2097152L;
    case _SC_CHILD_MAX:
        return 4096L;
    case _SC_CLK_TCK:
        return 100L;
    case _SC_NGROUPS_MAX:
        return 64L;
    case _SC_LINE_MAX:
        return 4096L;
    case _SC_IOV_MAX:
        return 1024L;
    case _SC_GETGR_R_SIZE_MAX:
    case _SC_GETPW_R_SIZE_MAX:
        return 1024L;
    case _SC_LOGIN_NAME_MAX:
    case _SC_TTY_NAME_MAX:
        return 64L;
    case _SC_SYMLOOP_MAX:
        return 40L;
    case _SC_HOST_NAME_MAX:
        return 255L;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
        return 4L;
    default:
        errno = EINVAL;
        return -1L;
    }
}
long fpathconf(int fd, int name)
{
    (void)fd;
    switch (name)
    {
    case _PC_LINK_MAX:
        return 127L;
    case _PC_MAX_CANON:
        return 255L;
    case _PC_MAX_INPUT:
        return 255L;
    case _PC_NAME_MAX:
        return 255L;
    case _PC_PATH_MAX:
        return 4096L;
    case _PC_PIPE_BUF:
        return 4096L;
    default:
        errno = EINVAL;
        return -1L;
    }
}
long pathconf(const char *path, int name)
{
    if (!path || !path[0])
    {
        errno = ENOENT;
        return -1L;
    }
    return fpathconf(-1, name);
}
int getpagesize(void)
{
    return 4096;
}

// end