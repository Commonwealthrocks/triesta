// epoll.c
// last updated: 12/12/2026
#include <errno.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <triesta_types.h>
#include <unistd.h>
extern i64 __syscall_ret(i64 ret);
int eventfd(unsigned int initval, int flags)
{
    return (int)__syscall_ret(syscall2(SYS_EVENTFD, (i64)initval, (i64)flags));
}
int eventfd_read(int fd, eventfd_t *value)
{
    if (!value)
    {
        errno = EFAULT;
        return -1;
    }
    return (read(fd, value, sizeof(eventfd_t)) == (isize)sizeof(eventfd_t)) ? 0 : -1;
}
int eventfd_write(int fd, eventfd_t value)
{
    return (write(fd, &value, sizeof(eventfd_t)) == (isize)sizeof(eventfd_t)) ? 0 : -1;
}
int timerfd_create(int clockid, int flags)
{
    return (int)__syscall_ret(syscall2(SYS_TIMERFD_CREATE, (i64)clockid, (i64)flags));
}
int timerfd_settime(int fd, int flags, const struct itimerspec *new_value, struct itimerspec *old_value)
{
    struct sys_timerfd_settime_args args;
    args.new_val = new_value;
    args.old_val = old_value;
    return (int)__syscall_ret(syscall3(SYS_TIMERFD_SETTIME, (i64)fd, (i64)flags, (i64)&args));
}
int timerfd_gettime(int fd, struct itimerspec *curr_value)
{
    return (int)__syscall_ret(syscall2(SYS_TIMERFD_GETTIME, (i64)fd, (i64)curr_value));
}
int epoll_create(int size)
{
    if (size <= 0)
    {
        errno = EINVAL;
        return -1;
    }
    return epoll_create1(0);
}
int epoll_create1(int flags)
{
    return (int)__syscall_ret(syscall1(SYS_EPOLL_CREATE, (i64)flags));
}
int epoll_ctl(int epfd, int op, int fd, struct epoll_event *event)
{
    struct sys_epoll_ctl_args args;
    args.epfd = epfd;
    args.op = op;
    args.fd = fd;
    args.events = event ? event->events : 0U;
    args.data = event ? event->data.u64 : 0ULL;
    if ((op == EPOLL_CTL_ADD || op == EPOLL_CTL_MOD) && !event)
    {
        errno = EFAULT;
        return -1;
    }
    return (int)__syscall_ret(syscall1(SYS_EPOLL_CTL, (i64)&args));
}
int epoll_wait(int epfd, struct epoll_event *events, int maxevents, int timeout)
{
    struct sys_epoll_wait_args args;
    args.epfd = epfd;
    args.maxevents = maxevents;
    args.timeout_ms = timeout;
    args.pad = 0;
    args.events = events;
    return (int)__syscall_ret(syscall1(SYS_EPOLL_WAIT, (i64)&args));
}
int epoll_pwait(int epfd, struct epoll_event *events, int maxevents, int timeout, const sigset_t *sigmask)
{
    sigset_t saved;
    bool has_saved = false;
    if (sigmask)
    {
        if (sigprocmask(SIG_SETMASK, sigmask, &saved) != 0)
            return -1;
        has_saved = true;
    }
    int rc = epoll_wait(epfd, events, maxevents, timeout);
    int saved_err = errno;
    if (has_saved)
        sigprocmask(SIG_SETMASK, &saved, NULL);
    errno = saved_err;
    return rc;
}

// end