// unistd_proc.c
// last updated: 26/12/2026
#include "unistd_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/time.h>
int exec(const char *path)
{
    return (int)__syscall_keep_ret(syscall3(SYS_EXEC, (i64)path, 0, 0));
}
int exec2(const char *path, const char *args)
{
    return (int)__syscall_keep_ret(syscall3(SYS_EXEC, (i64)path, (i64)args, 0));
}
int execve(const char *path, char *const argv[], char *const envp[])
{
    return (int)__syscall_ret(syscall3(SYS_EXECVE, (i64)path, (i64)argv, (i64)envp));
}
int execv(const char *path, char *const argv[])
{
    return execve(path, argv, environ);
}
static bool is_drive_colon_at(const char *entry_start, const char *colon_pos)
{
    if (!entry_start || !colon_pos || *colon_pos != ':')
        return false;
    usize idx = (usize)(colon_pos - entry_start);
    if (idx == 1)
    {
        char c = entry_start[0];
        bool is_alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        return is_alpha && (colon_pos[1] == '/' || colon_pos[1] == '\\');
    }
    if (idx >= 3 && entry_start[0] == '_')
    {
        usize k = 1;
        while (k + 1 < idx && entry_start[k] >= '0' && entry_start[k] <= '9')
            k++;
        char c = entry_start[idx - 1];
        bool is_alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        return k == idx - 1 && is_alpha && (colon_pos[1] == '/' || colon_pos[1] == '\\');
    }
    return false;
}
int execvp(const char *file, char *const argv[])
{
    if (!file || !file[0])
    {
        errno = ENOENT;
        return -1;
    }
    if (strchr(file, '/') || strchr(file, '\\'))
        return execve(file, argv, environ);
    const char *path_env = 0;
    if (environ)
    {
        for (int i = 0; environ[i]; i++)
        {
            if (strncmp(environ[i], "PATH=", 5) == 0)
            {
                path_env = environ[i] + 5;
                break;
            }
        }
    }
    if (!path_env)
        path_env = getenv("PATH");
    if (!path_env || !path_env[0])
        path_env = "/System/Commands";
    char buf[4096];
    const char *p = path_env;
    while (*p)
    {
        while (*p == ':' || *p == ';')
            p++;
        if (!*p)
            break;
        const char *sep = p;
        while (*sep && *sep != ';')
        {
            if (*sep == ':' && !is_drive_colon_at(p, sep))
                break;
            sep++;
        }
        usize dlen = (usize)(sep - p);
        usize flen = strlen(file);
        if (dlen > 0 && dlen + 1 + flen + 1 < sizeof(buf))
        {
            memcpy(buf, p, dlen);
            usize pos = dlen;
            if (buf[pos - 1] != '/' && buf[pos - 1] != '\\')
                buf[pos++] = '/';
            memcpy(buf + pos, file, flen + 1);
            execve(buf, argv, environ);
            if (!strstr(file, ".elf") && pos + flen + 5 < sizeof(buf))
            {
                memcpy(buf + pos + flen, ".elf", 5);
                execve(buf, argv, environ);
            }
        }
        p = sep;
    }
    errno = ENOENT;
    return -1;
}
static int exec_variadic(const char *target, const char *arg, va_list ap, bool should_use_path)
{
    int cap = 32;
    int argc = 0;
    char **argv = (char **)malloc((usize)cap * sizeof(char *));
    if (!argv)
    {
        errno = ENOMEM;
        return -1;
    }
    argv[argc++] = (char *)arg;
    if (arg != NULL)
    {
        for (;;)
        {
            const char *next = va_arg(ap, const char *);
            if (argc + 1 >= cap)
            {
                int new_cap = cap * 2;
                char **resized = (char **)realloc(argv, (usize)new_cap * sizeof(char *));
                if (!resized)
                {
                    free(argv);
                    errno = ENOMEM;
                    return -1;
                }
                argv = resized;
                cap = new_cap;
            }
            argv[argc++] = (char *)next;
            if (!next)
                break;
        }
    }
    int rc = should_use_path ? execvp(target, argv) : execv(target, argv);
    int saved_err = errno;
    free(argv);
    errno = saved_err;
    return rc;
}
int execl(const char *path, const char *arg, ...)
{
    va_list ap;
    va_start(ap, arg);
    int rc = exec_variadic(path, arg, ap, false);
    va_end(ap);
    return rc;
}
int execlp(const char *file, const char *arg, ...)
{
    va_list ap;
    va_start(ap, arg);
    int rc = exec_variadic(file, arg, ap, true);
    va_end(ap);
    return rc;
}
int spawn(const char *path, const char *args) { return (int)__syscall_keep_ret(syscall3(SYS_EXEC, (i64)path, (i64)args, 1)); }
void *sbrk(long long increment)
{
    u64 current_brk = syscall3(SYS_BRK, 0, 0, 0);
    if (increment == 0)
        return (void *)current_brk;
    u64 new_brk = current_brk + (u64)increment;
    u64 res = syscall3(SYS_BRK, new_brk, 0, 0);
    if (res != new_brk)
    {
        errno = ENOMEM;
        return (void *)-1;
    }
    return (void *)current_brk;
}
int getpid(void) { return (int)syscall0(SYS_GETPID); }
int getppid(void) { return (int)syscall0(SYS_GETPPID); }
extern void __pthread_atfork_prepare(void);
extern void __pthread_atfork_parent(void);
extern void __pthread_atfork_child(void);
int fork(void)
{
    __pthread_atfork_prepare();
    int rc = (int)__syscall_ret(syscall0(SYS_FORK));
    if (rc == 0)
        __pthread_atfork_child();
    else
        __pthread_atfork_parent();
    return rc;
}
int vfork(void)
{
    return fork();
}
int waitpid(int pid, int *status, int options) { return (int)__syscall_ret(syscall3(SYS_WAITPID, (i64)pid, (i64)status, (i64)options)); }
int wait(int *status) { return waitpid(-1, status, 0); }
pid_t wait3(int *status, int options, struct rusage *rusage)
{
    if (rusage)
        memset(rusage, 0, sizeof(*rusage));
    return (pid_t)waitpid(-1, status, options);
}
pid_t wait4(pid_t pid, int *status, int options, struct rusage *rusage)
{
    if (rusage)
        memset(rusage, 0, sizeof(*rusage));
    return (pid_t)waitpid((int)pid, status, options);
}
void _exit(int status)
{
    syscall1(SYS_EXIT, (i64)status);
    for (;;)
    {
    }
}
int poweroff(void) { return (int)syscall0(SYS_POWEROFF); }
int reboot(void) { return (int)syscall1(SYS_POWEROFF, 1); }
unsigned int sleep(unsigned int seconds)
{
    if (seconds == 0)
        return 0;
    struct timespec req;
    struct timespec rem;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = 0;
    rem.tv_sec = 0;
    rem.tv_nsec = 0;
    int saved = errno;
    int rc = nanosleep(&req, &rem);
    errno = saved;
    if (rc < 0)
    {
        i64 left = (i64)rem.tv_sec + ((rem.tv_nsec > 0) ? 1LL : 0LL);
        return (left > 0) ? (unsigned int)left : 0U;
    }
    return 0;
}
unsigned int alarm(unsigned int seconds)
{
    struct itimerval itv;
    struct itimerval old;
    memset(&itv, 0, sizeof(itv));
    memset(&old, 0, sizeof(old));
    itv.it_value.tv_sec = (time_t)seconds;
    int saved = errno;
    int rc = setitimer(ITIMER_REAL, &itv, &old);
    errno = saved;
    if (rc < 0)
        return 0;
    u64 rem_sec = (old.it_value.tv_sec > 0) ? (u64)old.it_value.tv_sec : 0ULL;
    if (old.it_value.tv_usec >= 500000LL || (rem_sec == 0 && old.it_value.tv_usec > 0))
        rem_sec++;
    return (unsigned int)rem_sec;
}
useconds_t ualarm(useconds_t usecs, useconds_t interval)
{
    struct itimerval itv;
    struct itimerval old;
    memset(&itv, 0, sizeof(itv));
    memset(&old, 0, sizeof(old));
    itv.it_value.tv_sec = (time_t)(usecs / 1000000U);
    itv.it_value.tv_usec = (suseconds_t)(usecs % 1000000U);
    itv.it_interval.tv_sec = (time_t)(interval / 1000000U);
    itv.it_interval.tv_usec = (suseconds_t)(interval % 1000000U);
    int saved = errno;
    int rc = setitimer(ITIMER_REAL, &itv, &old);
    errno = saved;
    if (rc < 0)
        return 0;
    return (useconds_t)(old.it_value.tv_sec * 1000000LL + old.it_value.tv_usec);
}
int pause(void)
{
    poll(0, 0, -1);
    errno = EINTR;
    return -1;
}
void yield(void) { syscall0(SYS_YIELD); }
int sched_getcpu(void) { return (int)syscall0(SYS_GETCPU); }
int sched_yield(void) { return (int)syscall0(SYS_YIELD); }
int pledge(const char *promises, const char *execpromises)
{
    return (int)__syscall_ret(syscall2(SYS_PLEDGE, (i64)promises, (i64)execpromises));
}
int unveil(const char *path, const char *permissions) { return (int)__syscall_ret(syscall2(SYS_UNVEIL, (i64)path, (i64)permissions)); }
int daemon(int nochdir, int noclose)
{
    int pid = fork();
    if (pid < 0)
        return -1;
    if (pid > 0)
        _exit(0);
    if (setsid() < 0)
        return -1;
    if (!nochdir)
        chdir("/");
    if (!noclose)
    {
        int fd = open("/dev/null", O_RDWR, 0);
        if (fd >= 0)
        {
            dup2(fd, 0);
            dup2(fd, 1);
            dup2(fd, 2);
            if (fd > 2)
                close(fd);
        }
    }
    return 0;
}

// end