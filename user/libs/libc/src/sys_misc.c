// sys_misc.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <syslog.h>
#include <triesta_types.h>
#include <unistd.h>
#include <utime.h>
extern i64 __syscall_ret(i64 ret);
static char syslog_ident__[64] = "";
static int syslog_option__ = 0;
static int syslog_mask__ = 0xFF;
int getrlimit(int resource, struct rlimit *rlim)
{
    if (!rlim || resource < 0 || resource >= RLIM_NLIMITS)
    {
        errno = EINVAL;
        return -1;
    }
    if (resource == RLIMIT_NOFILE)
    {
        rlim->rlim_cur = 1024;
        rlim->rlim_max = 1024;
    }
    else if (resource == RLIMIT_STACK)
    {
        rlim->rlim_cur = 32 * 1024 * 1024ULL;
        rlim->rlim_max = 32 * 1024 * 1024ULL;
    }
    else
    {
        rlim->rlim_cur = RLIM_INFINITY;
        rlim->rlim_max = RLIM_INFINITY;
    }
    return 0;
}
int setrlimit(int resource, const struct rlimit *rlim)
{
    if (!rlim || resource < 0 || resource >= RLIM_NLIMITS)
    {
        errno = EINVAL;
        return -1;
    }
    return 0;
}
int getrusage(int who, struct rusage *usage)
{
    if (!usage || (who != RUSAGE_SELF && who != RUSAGE_CHILDREN))
    {
        errno = EINVAL;
        return -1;
    }
    memset(usage, 0, sizeof(*usage));
    return 0;
}
int utime(const char *filename, const struct utimbuf *times)
{
    return (int)__syscall_ret(syscall2(SYS_UTIME, (i64)filename, (i64)times));
}
int utimes(const char *filename, const struct timeval times[2])
{
    if (!times)
        return utime(filename, NULL);
    struct utimbuf tb;
    tb.actime = times[0].tv_sec;
    tb.modtime = times[1].tv_sec;
    return utime(filename, &tb);
}
int lutimes(const char *filename, const struct timeval times[2])
{
    return utimes(filename, times);
}
int utimensat(int dirfd, const char *pathname, const struct timespec times[2], int flags)
{
    (void)flags;
    if (!pathname)
    {
        errno = EFAULT;
        return -1;
    }
    if (dirfd != AT_FDCWD && pathname[0] != '/')
    {
        errno = ENOSYS;
        return -1;
    }
    if (!times)
        return utime(pathname, NULL);
    if (times[0].tv_nsec == UTIME_OMIT && times[1].tv_nsec == UTIME_OMIT)
        return 0;
    struct stat st;
    if ((times[0].tv_nsec == UTIME_OMIT || times[1].tv_nsec == UTIME_OMIT) && stat(pathname, &st) != 0)
        return -1;
    struct timespec now;
    if (times[0].tv_nsec == UTIME_NOW || times[1].tv_nsec == UTIME_NOW)
        clock_gettime(CLOCK_REALTIME, &now);
    struct utimbuf tb;
    if (times[0].tv_nsec == UTIME_NOW)
        tb.actime = now.tv_sec;
    else if (times[0].tv_nsec == UTIME_OMIT)
        tb.actime = st.st_atime;
    else
        tb.actime = times[0].tv_sec;
    if (times[1].tv_nsec == UTIME_NOW)
        tb.modtime = now.tv_sec;
    else if (times[1].tv_nsec == UTIME_OMIT)
        tb.modtime = st.st_mtime;
    else
        tb.modtime = times[1].tv_sec;
    return utime(pathname, &tb);
}
int futimens(int fd, const struct timespec times[2])
{
    (void)fd;
    (void)times;
    return 0;
}
int __popcountdi2(u64 a)
{
    a = a - ((a >> 1) & 0x5555555555555555ULL);
    a = (a & 0x3333333333333333ULL) + ((a >> 2) & 0x3333333333333333ULL);
    return (int)((((a + (a >> 4)) & 0x0F0F0F0F0F0F0F0FULL) * 0x0101010101010101ULL) >> 56);
}
int __popcountsi2(u32 a)
{
    a = a - ((a >> 1) & 0x55555555U);
    a = (a & 0x33333333U) + ((a >> 2) & 0x33333333U);
    return (int)((((a + (a >> 4)) & 0x0F0F0F0FU) * 0x01010101U) >> 24);
}
void openlog(const char *ident, int option, int facility)
{
    (void)facility;
    syslog_option__ = option;
    if (ident)
    {
        strncpy(syslog_ident__, ident, sizeof(syslog_ident__) - 1);
        syslog_ident__[sizeof(syslog_ident__) - 1] = '\0';
    }
    else
        syslog_ident__[0] = '\0';
}
void vsyslog(int priority, const char *format, va_list ap)
{
    int pri = LOG_PRI(priority);
    if (!(syslog_mask__ & LOG_MASK(pri)) || !format)
        return;
    if (syslog_option__ & LOG_PERROR)
    {
        if (syslog_ident__[0])
            fprintf(stderr, "%s: ", syslog_ident__);
        vfprintf(stderr, format, ap);
        fputc('\n', stderr);
    }
}
void syslog(int priority, const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    vsyslog(priority, format, ap);
    va_end(ap);
}
void closelog(void)
{
    syslog_ident__[0] = '\0';
    syslog_option__ = 0;
}
int setlogmask(int mask)
{
    int prev = syslog_mask__;
    if (mask != 0)
        syslog_mask__ = mask;
    return prev;
}
int setitimer(int which, const struct itimerval *new_value, struct itimerval *old_value)
{
    return (int)__syscall_ret(syscall3(SYS_SETITIMER, (i64)which, (i64)new_value, (i64)old_value));
}
int getitimer(int which, struct itimerval *curr_value)
{
    return (int)__syscall_ret(syscall2(SYS_GETITIMER, (i64)which, (i64)curr_value));
}
static const struct
{
    const char *name_;
    const char *proto_;
    int port_;
} known_services__[] = {
    {"ftp", "tcp", 21},
    {"ssh", "tcp", 22},
    {"telnet", "tcp", 23},
    {"smtp", "tcp", 25},
    {"domain", "udp", 53},
    {"domain", "tcp", 53},
    {"http", "tcp", 80},
    {"ntp", "udp", 123},
    {"https", "tcp", 443}};
static struct servent *fill_servent(const char *name, const char *proto, int port)
{
    static struct servent ent__;
    static char sname_buf__[32];
    static char sproto_buf__[8];
    static char *aliases__[1] = {NULL};
    strncpy(sname_buf__, name, sizeof(sname_buf__) - 1);
    sname_buf__[sizeof(sname_buf__) - 1] = '\0';
    strncpy(sproto_buf__, proto, sizeof(sproto_buf__) - 1);
    sproto_buf__[sizeof(sproto_buf__) - 1] = '\0';
    ent__.s_name = sname_buf__;
    ent__.s_aliases = aliases__;
    ent__.s_port = (int)htons((u16)port);
    ent__.s_proto = sproto_buf__;
    return &ent__;
}
struct servent *getservbyname(const char *name, const char *proto)
{
    if (!name)
        return NULL;
    for (usize i = 0; i < sizeof(known_services__) / sizeof(known_services__[0]); i++)
    {
        if (strcmp(name, known_services__[i].name_) == 0 && (!proto || !proto[0] || strcmp(proto, known_services__[i].proto_) == 0))
            return fill_servent(known_services__[i].name_, known_services__[i].proto_, known_services__[i].port_);
    }
    return NULL;
}
struct servent *getservbyport(int port, const char *proto)
{
    int hport = (int)ntohs((u16)port);
    for (usize i = 0; i < sizeof(known_services__) / sizeof(known_services__[0]); i++)
    {
        if (known_services__[i].port_ == hport && (!proto || !proto[0] || strcmp(proto, known_services__[i].proto_) == 0))
            return fill_servent(known_services__[i].name_, known_services__[i].proto_, known_services__[i].port_);
    }
    return NULL;
}
static const struct
{
    const char *name_;
    int proto_;
} known_protos__[] = {
    {"ip", 0},
    {"icmp", 1},
    {"tcp", 6},
    {"udp", 17},
    {"ipv6", 41},
    {"raw", 255}};
static struct protoent *fill_protoent(const char *name, int proto)
{
    static struct protoent pent__;
    static char pname_buf__[16];
    static char *paliases__[1] = {NULL};
    strncpy(pname_buf__, name, sizeof(pname_buf__) - 1);
    pname_buf__[sizeof(pname_buf__) - 1] = '\0';
    pent__.p_name = pname_buf__;
    pent__.p_aliases = paliases__;
    pent__.p_proto = proto;
    return &pent__;
}
struct protoent *getprotobyname(const char *name)
{
    if (!name)
        return NULL;
    for (usize i = 0; i < sizeof(known_protos__) / sizeof(known_protos__[0]); i++)
    {
        if (strcmp(name, known_protos__[i].name_) == 0)
            return fill_protoent(known_protos__[i].name_, known_protos__[i].proto_);
    }
    return NULL;
}
struct protoent *getprotobynumber(int proto)
{
    for (usize i = 0; i < sizeof(known_protos__) / sizeof(known_protos__[0]); i++)
    {
        if (known_protos__[i].proto_ == proto)
            return fill_protoent(known_protos__[i].name_, known_protos__[i].proto_);
    }
    return NULL;
}
u32 if_nametoindex(const char *ifname)
{
    if (!ifname)
        return 0;
    if (strcmp(ifname, "lo") == 0)
        return 1;
    if (strcmp(ifname, "eth0") == 0)
        return 2;
    return 0;
}
char *if_indextoname(u32 ifindex, char *ifname)
{
    if (!ifname)
        return NULL;
    if (ifindex == 1)
    {
        strcpy(ifname, "lo");
        return ifname;
    }
    if (ifindex == 2)
    {
        strcpy(ifname, "eth0");
        return ifname;
    }
    errno = ENXIO;
    return NULL;
}
int getpriority(int which, id_t who)
{
    (void)who;
    if (which != PRIO_PROCESS && which != PRIO_PGRP && which != PRIO_USER)
    {
        errno = EINVAL;
        return -1;
    }
    return 0;
}
int setpriority(int which, id_t who, int prio)
{
    (void)who;
    (void)prio;
    if (which != PRIO_PROCESS && which != PRIO_PGRP && which != PRIO_USER)
    {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

// end