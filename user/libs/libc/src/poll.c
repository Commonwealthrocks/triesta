// poll.c
// last updated: 17/11/2026
#include <errno.h>
#include <poll.h>
#include <sys/select.h>
#include <sys/syscall.h>
#include <triesta_types.h>
extern i64 __syscall_ret(i64 ret);
int poll(struct pollfd *fds, nfds_t nfds, int timeout)
{
    return (int)__syscall_ret(syscall3(SYS_POLL, (i64)fds, (i64)nfds, (i64)timeout));
}
int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds, struct timeval *timeout)
{
    if (nfds < 0 || nfds > FD_SETSIZE)
    {
        errno = EINVAL;
        return -1;
    }
    int timeout_ms = -1;
    if (timeout)
    {
        if (timeout->tv_sec < 0 || timeout->tv_usec < 0)
        {
            errno = EINVAL;
            return -1;
        }
        i64 total = (i64)timeout->tv_sec * 1000LL + (i64)(timeout->tv_usec + 999) / 1000LL;
        if (total > 2147483647LL)
            total = 2147483647LL;
        timeout_ms = (int)total;
    }
    struct pollfd pfds[FD_SETSIZE];
    nfds_t pcount = 0;
    for (int fd = 0; fd < nfds; fd++)
    {
        short ev = 0;
        if (readfds && FD_ISSET(fd, readfds))
            ev |= POLLIN;
        if (writefds && FD_ISSET(fd, writefds))
            ev |= POLLOUT;
        if (exceptfds && FD_ISSET(fd, exceptfds))
            ev |= POLLPRI;
        if (ev)
        {
            pfds[pcount].fd = fd;
            pfds[pcount].events = ev;
            pfds[pcount].revents = 0;
            pcount++;
        }
    }
    int rc = poll(pfds, pcount, timeout_ms);
    if (rc < 0)
        return -1;
    if (readfds)
        FD_ZERO(readfds);
    if (writefds)
        FD_ZERO(writefds);
    if (exceptfds)
        FD_ZERO(exceptfds);
    int total_bits = 0;
    for (nfds_t i = 0; i < pcount; i++)
    {
        int fd = pfds[i].fd;
        short rev = pfds[i].revents;
        if (rev & POLLNVAL)
        {
            errno = EBADF;
            return -1;
        }
        if (readfds && (rev & (POLLIN | POLLHUP | POLLERR)))
        {
            FD_SET(fd, readfds);
            total_bits++;
        }
        if (writefds && (rev & (POLLOUT | POLLERR)))
        {
            FD_SET(fd, writefds);
            total_bits++;
        }
        if (exceptfds && (rev & POLLPRI))
        {
            FD_SET(fd, exceptfds);
            total_bits++;
        }
    }
    return total_bits;
}

// end