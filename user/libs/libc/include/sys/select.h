// select.h
// last updated: 27/11/2026
#pragma once
#include <signal.h>
#include <sys/time.h>
#include <sys/types.h>
#include <stdint.h>
#include <time.h>
#ifdef __cplusplus
extern "C"
{
#endif
    int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds, struct timeval *timeout);
    int pselect(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds, const struct timespec *timeout, const sigset_t *sigmask);
#ifdef __cplusplus
}
#endif

// end