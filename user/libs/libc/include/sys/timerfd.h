// timerfd.h
// last updated: 12/12/2026
#pragma once
#include <time.h>
#define TFD_NONBLOCK 0x00800
#define TFD_CLOEXEC 0x80000
#define TFD_TIMER_ABSTIME 1
#ifdef __cplusplus
extern "C"
{
#endif
    int timerfd_create(int clockid, int flags);
    int timerfd_settime(int fd, int flags, const struct itimerspec *new_value, struct itimerspec *old_value);
    int timerfd_gettime(int fd, struct itimerspec *curr_value);
#ifdef __cplusplus
}
#endif

// end