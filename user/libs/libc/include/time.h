// time.h
// last updated: 26/12/2026
#pragma once
#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long long time_t;
#endif
#ifndef _SUSECONDS_T_DEFINED
#define _SUSECONDS_T_DEFINED
typedef long long suseconds_t;
#endif
#ifndef _USECONDS_T_DEFINED
#define _USECONDS_T_DEFINED
typedef unsigned int useconds_t;
#endif
#ifndef _CLOCKID_T_DEFINED
#define _CLOCKID_T_DEFINED
typedef int clockid_t;
#endif
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3
#define TIMER_ABSTIME 1
struct timespec
{
    time_t tv_sec;
    long long tv_nsec;
};
#ifndef _STRUCT_ITIMERSPEC_DEFINED
#define _STRUCT_ITIMERSPEC_DEFINED
struct itimerspec
{
    struct timespec it_interval;
    struct timespec it_value;
};
#endif
struct timeval
{
    time_t tv_sec;
    suseconds_t tv_usec;
};
struct rtc_time
{
    unsigned int year;
    unsigned int month;
    unsigned int day;
    unsigned int hour;
    unsigned int minute;
    unsigned int second;
};
#include <stddef.h>
#ifndef _CLOCK_T_DEFINED
#define _CLOCK_T_DEFINED
typedef long long clock_t;
#endif
#define CLOCKS_PER_SEC 1000000L
struct tm
{
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};
#ifdef __cplusplus
extern "C"
{
#endif
    int getdate(struct rtc_time *time);
    int clock_gettime(clockid_t clk_id, struct timespec *tp);
    int clock_getres(clockid_t clk_id, struct timespec *res);
    int nanosleep(const struct timespec *req, struct timespec *rem);
    int clock_nanosleep(clockid_t clk_id, int flags, const struct timespec *req, struct timespec *rem);
    int usleep(useconds_t usec);
    time_t time(time_t *tloc);
    clock_t clock(void);
    double difftime(time_t time1, time_t time0);
    struct tm *gmtime(const time_t *timep);
    struct tm *gmtime_r(const time_t *timep, struct tm *result);
    struct tm *localtime(const time_t *timep);
    struct tm *localtime_r(const time_t *timep, struct tm *result);
    time_t mktime(struct tm *tm);
    time_t timegm(struct tm *tm);
    char *asctime(const struct tm *tm);
    char *asctime_r(const struct tm *tm, char *buf);
    char *ctime(const time_t *timep);
    char *ctime_r(const time_t *timep, char *buf);
    size_t strftime(char *s, size_t max, const char *format, const struct tm *tm);
    char *strptime(const char *s, const char *format, struct tm *tm);
    void tzset(void);
    extern long timezone;
    extern int daylight;
    extern char *tzname[2];
#ifdef __cplusplus
}
#endif

// end