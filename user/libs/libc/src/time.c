// time.c
// last updated: 26/12/2026
#include "errno.h"
#include "stdio.h"
#include "sys/syscall.h"
#include "sys/time.h"
#include "sys/times.h"
#include "time.h"
#include <triesta_types.h>
int getdate(struct rtc_time *time)
{
    u32 info[8];
    if (syscall1(SYS_RTC, (i64)info))
    {
        time->year = info[0];
        time->month = info[1];
        time->day = info[2];
        time->hour = info[3];
        time->minute = info[4];
        time->second = info[5];
        return 1;
    }
    return 0;
}
int clock_gettime(clockid_t clk_id, struct timespec *tp)
{
    if (!tp)
    {
        errno = EFAULT;
        return -1;
    }
    i64 ret = syscall2(SYS_CLOCK_GETTIME, (i64)clk_id, (i64)tp);
    if (ret < 0)
    {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}
int clock_getres(clockid_t clk_id, struct timespec *res)
{
    if (clk_id != CLOCK_REALTIME && clk_id != CLOCK_MONOTONIC && clk_id != CLOCK_PROCESS_CPUTIME_ID && clk_id != CLOCK_THREAD_CPUTIME_ID)
    {
        errno = EINVAL;
        return -1;
    }
    if (res)
    {
        res->tv_sec = 0;
        res->tv_nsec = 1000LL;
    }
    return 0;
}
int nanosleep(const struct timespec *req, struct timespec *rem)
{
    if (!req)
    {
        errno = EFAULT;
        return -1;
    }
    i64 ret = syscall2(SYS_NANOSLEEP, (i64)req, (i64)rem);
    if (ret < 0)
    {
        errno = (int)-ret;
        return -1;
    }
    return 0;
}
int clock_nanosleep(clockid_t clk_id, int flags, const struct timespec *req, struct timespec *rem)
{
    if (!req || req->tv_sec < 0 || req->tv_nsec < 0 || req->tv_nsec >= 1000000000LL)
        return EINVAL;
    if (clk_id != CLOCK_REALTIME && clk_id != CLOCK_MONOTONIC)
        return EINVAL;
    if (flags != 0 && flags != TIMER_ABSTIME)
        return EINVAL;
    struct timespec rel = *req;
    if (flags & TIMER_ABSTIME)
    {
        struct timespec now;
        if (clock_gettime(clk_id, &now) < 0)
            return errno;
        rel.tv_sec = req->tv_sec - now.tv_sec;
        rel.tv_nsec = req->tv_nsec - now.tv_nsec;
        if (rel.tv_nsec < 0)
        {
            rel.tv_sec--;
            rel.tv_nsec += 1000000000LL;
        }
        if (rel.tv_sec < 0 || (rel.tv_sec == 0 && rel.tv_nsec == 0))
            return 0;
    }
    i64 ret = syscall2(SYS_NANOSLEEP, (i64)&rel, (flags & TIMER_ABSTIME) ? 0 : (i64)rem);
    return (ret < 0) ? (int)(-ret) : 0;
}
int usleep(useconds_t usec)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(usec / 1000000);
    ts.tv_nsec = (i64)(usec % 1000000) * 1000LL;
    return nanosleep(&ts, NULL);
}
time_t time(time_t *tloc)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) < 0)
        return (time_t)-1;
    if (tloc)
        *tloc = ts.tv_sec;
    return ts.tv_sec;
}
int gettimeofday(struct timeval *tv, struct timezone *tz)
{
    if (tz)
    {
        tz->tz_minuteswest = 0;
        tz->tz_dsttime = 0;
    }
    if (!tv)
        return 0;
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) < 0)
        return -1;
    tv->tv_sec = ts.tv_sec;
    tv->tv_usec = (suseconds_t)(ts.tv_nsec / 1000LL);
    return 0;
}
clock_t clock(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
        return (clock_t)-1;
    return (clock_t)(ts.tv_sec * 1000000LL + ts.tv_nsec / 1000LL);
}
clock_t times(struct tms *buf)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
        return (clock_t)-1;
    clock_t ticks = (clock_t)(ts.tv_sec * 100LL + ts.tv_nsec / 10000000LL);
    if (buf)
    {
        buf->tms_utime = ticks;
        buf->tms_stime = 0;
        buf->tms_cutime = 0;
        buf->tms_cstime = 0;
    }
    return ticks;
}
double difftime(time_t time1, time_t time0)
{
    return (double)(time1 - time0);
}
static bool is_leap_year(i64 y)
{
    return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}
struct tm *gmtime_r(const time_t *timep, struct tm *result)
{
    if (!timep || !result)
        return NULL;
    i64 t = (i64)*timep;
    i64 days = t / 86400LL;
    i64 rem = t % 86400LL;
    if (rem < 0)
    {
        rem += 86400LL;
        days--;
    }
    result->tm_hour = (int)(rem / 3600LL);
    rem %= 3600LL;
    result->tm_min = (int)(rem / 60LL);
    result->tm_sec = (int)(rem % 60LL);
    i64 wday = (days + 4) % 7;
    if (wday < 0)
        wday += 7;
    result->tm_wday = (int)wday;
    i64 z = days + 719468LL;
    i64 era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    i64 doe = z - era * 146097LL;
    i64 yoe = (doe - doe / 1460LL + doe / 36524LL - doe / 146096LL) / 365LL;
    i64 y = yoe + era * 400LL;
    i64 doy = doe - (365LL * yoe + yoe / 4LL - yoe / 100LL);
    i64 mp = (5LL * doy + 2LL) / 153LL;
    i64 d = doy - (153LL * mp + 2LL) / 5LL + 1LL;
    i64 m = mp + (mp < 10 ? 3LL : -9LL);
    y += (m <= 2);
    static const int cum_days__[2][12] = {
        {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334},
        {0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335}};
    int leap = is_leap_year(y) ? 1 : 0;
    result->tm_year = (int)(y - 1900LL);
    result->tm_mon = (int)(m - 1LL);
    result->tm_mday = (int)d;
    result->tm_yday = cum_days__[leap][result->tm_mon] + (result->tm_mday - 1);
    result->tm_isdst = 0;
    return result;
}
struct tm *gmtime(const time_t *timep)
{
    static struct tm buf__;
    return gmtime_r(timep, &buf__);
}
struct tm *localtime_r(const time_t *timep, struct tm *result)
{
    return gmtime_r(timep, result);
}
struct tm *localtime(const time_t *timep)
{
    static struct tm buf__;
    return localtime_r(timep, &buf__);
}
time_t mktime(struct tm *tm)
{
    if (!tm)
        return (time_t)-1;
    i64 y = (i64)tm->tm_year + 1900LL;
    i64 m = (i64)tm->tm_mon + 1LL;
    while (m > 12)
    {
        m -= 12;
        y++;
    }
    while (m < 1)
    {
        m += 12;
        y--;
    }
    i64 y_adj = y - (m <= 2);
    i64 era = (y_adj >= 0 ? y_adj : y_adj - 399LL) / 400LL;
    i64 yoe = y_adj - era * 400LL;
    i64 doy = (153LL * (m + (m > 2 ? -3LL : 9LL)) + 2LL) / 5LL + (i64)tm->tm_mday - 1LL;
    i64 doe = yoe * 365LL + yoe / 4LL - yoe / 100LL + doy;
    i64 days = era * 146097LL + doe - 719468LL;
    i64 total = days * 86400LL + (i64)tm->tm_hour * 3600LL + (i64)tm->tm_min * 60LL + (i64)tm->tm_sec;
    time_t t = (time_t)total;
    gmtime_r(&t, tm);
    return t;
}
time_t timegm(struct tm *tm)
{
    return mktime(tm);
}
char *asctime_r(const struct tm *tm, char *buf)
{
    static const char *wdays__[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *mons__[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (!tm || !buf)
        return NULL;
    int w = (tm->tm_wday >= 0 && tm->tm_wday < 7) ? tm->tm_wday : 0;
    int m = (tm->tm_mon >= 0 && tm->tm_mon < 12) ? tm->tm_mon : 0;
    snprintf(buf, 26, "%s %s %2d %02d:%02d:%02d %d\n", wdays__[w], mons__[m], tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec, tm->tm_year + 1900);
    return buf;
}
char *asctime(const struct tm *tm)
{
    static char buf__[32];
    return asctime_r(tm, buf__);
}
char *ctime_r(const time_t *timep, char *buf)
{
    struct tm tm_res;
    if (!timep || !buf || !localtime_r(timep, &tm_res))
        return NULL;
    return asctime_r(&tm_res, buf);
}
char *ctime(const time_t *timep)
{
    struct tm *t = localtime(timep);
    return t ? asctime(t) : NULL;
}
size_t strftime(char *s, size_t max, const char *format, const struct tm *tm)
{
    if (!s || !format || !tm || max == 0)
        return 0;
    static const char *wdays_s__[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *wdays_f__[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *mons_s__[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static const char *mons_f__[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    int wd = (tm->tm_wday >= 0 && tm->tm_wday < 7) ? tm->tm_wday : 0;
    int mo = (tm->tm_mon >= 0 && tm->tm_mon < 12) ? tm->tm_mon : 0;
    usize out = 0;
    for (usize i = 0; format[i]; i++)
    {
        if (format[i] != '%')
        {
            if (out + 1 >= max)
            {
                s[0] = '\0';
                return 0;
            }
            s[out++] = format[i];
            continue;
        }
        i++;
        if (format[i] == 'E' || format[i] == 'O')
            i++;
        if (!format[i])
            break;
        char tmp[64];
        tmp[0] = '\0';
        int hr12 = tm->tm_hour % 12;
        if (hr12 == 0)
            hr12 = 12;
        switch (format[i])
        {
        case 'Y':
            snprintf(tmp, sizeof(tmp), "%04d", tm->tm_year + 1900);
            break;
        case 'C':
            snprintf(tmp, sizeof(tmp), "%02d", (tm->tm_year + 1900) / 100);
            break;
        case 'y':
            snprintf(tmp, sizeof(tmp), "%02d", ((tm->tm_year + 1900) % 100 + 100) % 100);
            break;
        case 'm':
            snprintf(tmp, sizeof(tmp), "%02d", tm->tm_mon + 1);
            break;
        case 'd':
            snprintf(tmp, sizeof(tmp), "%02d", tm->tm_mday);
            break;
        case 'e':
            snprintf(tmp, sizeof(tmp), "%2d", tm->tm_mday);
            break;
        case 'H':
            snprintf(tmp, sizeof(tmp), "%02d", tm->tm_hour);
            break;
        case 'I':
            snprintf(tmp, sizeof(tmp), "%02d", hr12);
            break;
        case 'M':
            snprintf(tmp, sizeof(tmp), "%02d", tm->tm_min);
            break;
        case 'S':
            snprintf(tmp, sizeof(tmp), "%02d", tm->tm_sec);
            break;
        case 'p':
            snprintf(tmp, sizeof(tmp), "%s", (tm->tm_hour >= 12) ? "PM" : "AM");
            break;
        case 'P':
            snprintf(tmp, sizeof(tmp), "%s", (tm->tm_hour >= 12) ? "pm" : "am");
            break;
        case 'a':
            snprintf(tmp, sizeof(tmp), "%s", wdays_s__[wd]);
            break;
        case 'A':
            snprintf(tmp, sizeof(tmp), "%s", wdays_f__[wd]);
            break;
        case 'b':
        case 'h':
            snprintf(tmp, sizeof(tmp), "%s", mons_s__[mo]);
            break;
        case 'B':
            snprintf(tmp, sizeof(tmp), "%s", mons_f__[mo]);
            break;
        case 'c':
            snprintf(tmp, sizeof(tmp), "%s %s %2d %02d:%02d:%02d %04d", wdays_s__[wd], mons_s__[mo], tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec, tm->tm_year + 1900);
            break;
        case 'D':
        case 'x':
            snprintf(tmp, sizeof(tmp), "%02d/%02d/%02d", tm->tm_mon + 1, tm->tm_mday, ((tm->tm_year + 1900) % 100 + 100) % 100);
            break;
        case 'F':
            snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
            break;
        case 'T':
        case 'X':
            snprintf(tmp, sizeof(tmp), "%02d:%02d:%02d", tm->tm_hour, tm->tm_min, tm->tm_sec);
            break;
        case 'R':
            snprintf(tmp, sizeof(tmp), "%02d:%02d", tm->tm_hour, tm->tm_min);
            break;
        case 'r':
            snprintf(tmp, sizeof(tmp), "%02d:%02d:%02d %s", hr12, tm->tm_min, tm->tm_sec, (tm->tm_hour >= 12) ? "PM" : "AM");
            break;
        case 'j':
            snprintf(tmp, sizeof(tmp), "%03d", tm->tm_yday + 1);
            break;
        case 'u':
            snprintf(tmp, sizeof(tmp), "%d", (wd == 0) ? 7 : wd);
            break;
        case 'w':
            snprintf(tmp, sizeof(tmp), "%d", wd);
            break;
        case 's':
        {
            struct tm copy = *tm;
            snprintf(tmp, sizeof(tmp), "%lld", (long long)mktime(&copy));
            break;
        }
        case 'z':
            snprintf(tmp, sizeof(tmp), "+0000");
            break;
        case 'Z':
            snprintf(tmp, sizeof(tmp), "UTC");
            break;
        case 'n':
            tmp[0] = '\n';
            tmp[1] = '\0';
            break;
        case 't':
            tmp[0] = '\t';
            tmp[1] = '\0';
            break;
        case '%':
            tmp[0] = '%';
            tmp[1] = '\0';
            break;
        default:
            tmp[0] = '%';
            tmp[1] = format[i];
            tmp[2] = '\0';
            break;
        }
        for (usize k = 0; tmp[k]; k++)
        {
            if (out + 1 >= max)
            {
                s[0] = '\0';
                return 0;
            }
            s[out++] = tmp[k];
        }
    }
    s[out] = '\0';
    return (size_t)out;
}
static int match_ci_prefix(const char *s, const char *word)
{
    int i = 0;
    while (word[i])
    {
        char a = s[i];
        char b = word[i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z')
            b = (char)(b + 32);
        if (a != b)
            return 0;
        i++;
    }
    return i;
}
static const char *parse_uint_range(const char *s, int max_digits, int min_v, int max_v, int *out)
{
    int val = 0;
    int digs = 0;
    while (digs < max_digits && s[digs] >= '0' && s[digs] <= '9')
    {
        val = val * 10 + (s[digs] - '0');
        digs++;
    }
    if (digs == 0 || val < min_v || val > max_v)
        return NULL;
    *out = val;
    return s + digs;
}
static const char *skip_ws(const char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\v' || *s == '\f')
        s++;
    return s;
}
char *strptime(const char *s, const char *format, struct tm *tm)
{
    static const char *const wdays_f__[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *const wdays_s__[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const mons_f__[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    static const char *const mons_s__[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (!s || !format || !tm)
        return NULL;
    const char *p = s;
    for (usize i = 0; format[i]; i++)
    {
        char c = format[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f')
        {
            p = skip_ws(p);
            continue;
        }
        if (c != '%')
        {
            if (*p != c)
                return NULL;
            p++;
            continue;
        }
        i++;
        if (format[i] == 'E' || format[i] == 'O')
            i++;
        if (!format[i])
            return NULL;
        int val = 0;
        switch (format[i])
        {
        case '%':
            if (*p != '%')
                return NULL;
            p++;
            break;
        case 'n':
        case 't':
            p = skip_ws(p);
            break;
        case 'Y':
            p = parse_uint_range(p, 4, 0, 9999, &val);
            if (!p)
                return NULL;
            tm->tm_year = val - 1900;
            break;
        case 'y':
            p = parse_uint_range(p, 2, 0, 99, &val);
            if (!p)
                return NULL;
            tm->tm_year = (val >= 69) ? val : (val + 100);
            break;
        case 'C':
            p = parse_uint_range(p, 2, 0, 99, &val);
            if (!p)
                return NULL;
            tm->tm_year = val * 100 - 1900;
            break;
        case 'm':
            p = parse_uint_range(p, 2, 1, 12, &val);
            if (!p)
                return NULL;
            tm->tm_mon = val - 1;
            break;
        case 'd':
        case 'e':
            p = skip_ws(p);
            p = parse_uint_range(p, 2, 1, 31, &val);
            if (!p)
                return NULL;
            tm->tm_mday = val;
            break;
        case 'H':
            p = parse_uint_range(p, 2, 0, 23, &val);
            if (!p)
                return NULL;
            tm->tm_hour = val;
            break;
        case 'I':
            p = parse_uint_range(p, 2, 1, 12, &val);
            if (!p)
                return NULL;
            tm->tm_hour = (val == 12) ? 0 : val;
            break;
        case 'p':
            if (match_ci_prefix(p, "am"))
            {
                if (tm->tm_hour == 12)
                    tm->tm_hour = 0;
                p += 2;
            }
            else if (match_ci_prefix(p, "pm"))
            {
                if (tm->tm_hour < 12)
                    tm->tm_hour += 12;
                p += 2;
            }
            else
            {
                return NULL;
            }
            break;
        case 'M':
            p = parse_uint_range(p, 2, 0, 59, &val);
            if (!p)
                return NULL;
            tm->tm_min = val;
            break;
        case 'S':
            p = parse_uint_range(p, 2, 0, 60, &val);
            if (!p)
                return NULL;
            tm->tm_sec = val;
            break;
        case 'j':
            p = parse_uint_range(p, 3, 1, 366, &val);
            if (!p)
                return NULL;
            tm->tm_yday = val - 1;
            break;
        case 'w':
            p = parse_uint_range(p, 1, 0, 6, &val);
            if (!p)
                return NULL;
            tm->tm_wday = val;
            break;
        case 'u':
            p = parse_uint_range(p, 1, 1, 7, &val);
            if (!p)
                return NULL;
            tm->tm_wday = (val == 7) ? 0 : val;
            break;
        case 'a':
        case 'A':
        {
            int matched = 0;
            for (int d = 0; d < 7; d++)
            {
                int l = match_ci_prefix(p, wdays_f__[d]);
                if (!l)
                    l = match_ci_prefix(p, wdays_s__[d]);
                if (l > 0)
                {
                    tm->tm_wday = d;
                    p += l;
                    matched = 1;
                    break;
                }
            }
            if (!matched)
                return NULL;
            break;
        }
        case 'b':
        case 'B':
        case 'h':
        {
            int matched = 0;
            for (int m = 0; m < 12; m++)
            {
                int l = match_ci_prefix(p, mons_f__[m]);
                if (!l)
                    l = match_ci_prefix(p, mons_s__[m]);
                if (l > 0)
                {
                    tm->tm_mon = m;
                    p += l;
                    matched = 1;
                    break;
                }
            }
            if (!matched)
                return NULL;
            break;
        }
        case 'F':
            p = strptime(p, "%Y-%m-%d", tm);
            if (!p)
                return NULL;
            break;
        case 'T':
        case 'X':
            p = strptime(p, "%H:%M:%S", tm);
            if (!p)
                return NULL;
            break;
        case 'R':
            p = strptime(p, "%H:%M", tm);
            if (!p)
                return NULL;
            break;
        case 'D':
        case 'x':
            p = strptime(p, "%m/%d/%y", tm);
            if (!p)
                return NULL;
            break;
        case 'z':
            if (*p == 'Z' || *p == 'z')
            {
                p++;
            }
            else if (*p == '+' || *p == '-')
            {
                p++;
                int zh = 0;
                int zm = 0;
                p = parse_uint_range(p, 2, 0, 23, &zh);
                if (!p)
                    return NULL;
                if (*p == ':')
                    p++;
                p = parse_uint_range(p, 2, 0, 59, &zm);
                if (!p)
                    return NULL;
            }
            else
            {
                return NULL;
            }
            break;
        case 'Z':
            while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))
                p++;
            break;
        default:
            return NULL;
        }
    }
    return (char *)p;
}
long timezone = 0;
int daylight = 0;
static char tz_utc_str__[] = "UTC";
char *tzname[2] = {tz_utc_str__, tz_utc_str__};
void tzset(void)
{
}

// end