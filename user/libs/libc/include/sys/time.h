// time.h
// last updated: 27/11/2026
#pragma once
#define _SYS_TIME_H 1
#include <time.h>
#ifdef __cplusplus
extern "C"
{
#endif
    struct timezone
    {
        int tz_minuteswest;
        int tz_dsttime;
    };
#define ITIMER_REAL 0
#define ITIMER_VIRTUAL 1
#define ITIMER_PROF 2
    struct itimerval
    {
        struct timeval it_interval;
        struct timeval it_value;
    };
    int gettimeofday(struct timeval *tv, struct timezone *tz);
    int setitimer(int which, const struct itimerval *new_value, struct itimerval *old_value);
    int getitimer(int which, struct itimerval *curr_value);
    int utimes(const char *filename, const struct timeval times[2]);
    int lutimes(const char *filename, const struct timeval times[2]);
#define timerisset(tvp) ((tvp)->tv_sec || (tvp)->tv_usec)
#define timerclear(tvp) ((tvp)->tv_sec = (tvp)->tv_usec = 0)
#define timercmp(a, b, CMP) (((a)->tv_sec == (b)->tv_sec) ? ((a)->tv_usec CMP(b)->tv_usec) : ((a)->tv_sec CMP(b)->tv_sec))
#define timeradd(a, b, result)                           \
    do                                                   \
    {                                                    \
        (result)->tv_sec = (a)->tv_sec + (b)->tv_sec;    \
        (result)->tv_usec = (a)->tv_usec + (b)->tv_usec; \
        if ((result)->tv_usec >= 1000000)                \
        {                                                \
            ++(result)->tv_sec;                          \
            (result)->tv_usec -= 1000000;                \
        }                                                \
    } while (0)
#define timersub(a, b, result)                           \
    do                                                   \
    {                                                    \
        (result)->tv_sec = (a)->tv_sec - (b)->tv_sec;    \
        (result)->tv_usec = (a)->tv_usec - (b)->tv_usec; \
        if ((result)->tv_usec < 0)                       \
        {                                                \
            --(result)->tv_sec;                          \
            (result)->tv_usec += 1000000;                \
        }                                                \
    } while (0)
#ifdef __cplusplus
}
#endif

// end