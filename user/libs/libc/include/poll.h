// poll.h
// last updated: 20/12/2026
#pragma once
#include <signal.h>
#include <time.h>
struct pollfd
{
    int fd;
    short events;
    short revents;
};
typedef unsigned long nfds_t;
#define POLLIN 0x0001
#define POLLPRI 0x0002
#define POLLOUT 0x0004
#define POLLERR 0x0008
#define POLLHUP 0x0010
#define POLLNVAL 0x0020
#define POLLRDHUP 0x2000
#ifdef __cplusplus
extern "C"
{
#endif
    int poll(struct pollfd *fds, nfds_t nfds, int timeout);
    int ppoll(struct pollfd *fds, nfds_t nfds, const struct timespec *tmo_p, const sigset_t *sigmask);
#ifdef __cplusplus
}
#endif

// end