// sys_time.c
// last updated: 17/11/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "arch/tsc.h"
#include "core/io.h"
#include "core/task.h"
#include "fs/vfs.h"
#include "dlib/string.h"
extern volatile u64 timer_ticks__;
#define CMOS_ADDRESS 0x70
#define CMOS_DATA 0x71
int sys_tz_offset__ = 0;
static u64 last_tz_refresh_tick__ = 0;
struct kernel_timespec
{
    i64 tv_sec_;
    i64 tv_nsec_;
};
struct rtc_raw_time
{
    u8 second_;
    u8 minute_;
    u8 hour_;
    u8 day_;
    u8 month_;
    u8 year_;
    u8 century_;
};
static inline bool is_rtc_updating(void)
{
    outb(CMOS_ADDRESS, 0x0A);
    return (inb(CMOS_DATA) & 0x80) != 0;
}
static inline u8 fetch_rtc_reg(int reg)
{
    outb(CMOS_ADDRESS, (u8)reg);
    return inb(CMOS_DATA);
}
static inline bool is_leap_year(int y)
{
    return (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
}
static void rtc_read_utc(struct rtc_raw_time *out)
{
    struct rtc_raw_time last;
    while (is_rtc_updating())
    {
    }
    out->second_ = fetch_rtc_reg(0x00);
    out->minute_ = fetch_rtc_reg(0x02);
    out->hour_ = fetch_rtc_reg(0x04);
    out->day_ = fetch_rtc_reg(0x07);
    out->month_ = fetch_rtc_reg(0x08);
    out->year_ = fetch_rtc_reg(0x09);
    out->century_ = fetch_rtc_reg(0x32);
    do
    {
        last = *out;
        while (is_rtc_updating())
        {
        }
        out->second_ = fetch_rtc_reg(0x00);
        out->minute_ = fetch_rtc_reg(0x02);
        out->hour_ = fetch_rtc_reg(0x04);
        out->day_ = fetch_rtc_reg(0x07);
        out->month_ = fetch_rtc_reg(0x08);
        out->year_ = fetch_rtc_reg(0x09);
        out->century_ = fetch_rtc_reg(0x32);
    } while ((last.second_ != out->second_) || (last.minute_ != out->minute_) || (last.hour_ != out->hour_) || (last.day_ != out->day_) || (last.month_ != out->month_) || (last.year_ != out->year_) || (last.century_ != out->century_));
    u8 reg_b = fetch_rtc_reg(0x0B);
    if (!(reg_b & 0x04))
    {
        out->second_ = (u8)((out->second_ & 0x0F) + ((out->second_ / 16) * 10));
        out->minute_ = (u8)((out->minute_ & 0x0F) + ((out->minute_ / 16) * 10));
        out->hour_ = (u8)(((out->hour_ & 0x0F) + (((out->hour_ & 0x70) / 16) * 10)) | (out->hour_ & 0x80));
        out->day_ = (u8)((out->day_ & 0x0F) + ((out->day_ / 16) * 10));
        out->month_ = (u8)((out->month_ & 0x0F) + ((out->month_ / 16) * 10));
        out->year_ = (u8)((out->year_ & 0x0F) + ((out->year_ / 16) * 10));
        if (out->century_ != 0)
            out->century_ = (u8)((out->century_ & 0x0F) + ((out->century_ / 16) * 10));
    }
    if (!(reg_b & 0x02) && (out->hour_ & 0x80))
        out->hour_ = (u8)(((out->hour_ & 0x7F) + 12) % 24);
    if (out->century_ == 0)
        out->century_ = 20;
}
u64 sys_time_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    // at 250Hz each tick is 4ms
    return timer_ticks__ * 4ULL;
}
static u64 fetch_boot_epoch_secs(void)
{
    static u64 cached_boot_epoch__ = 0;
    if (cached_boot_epoch__ != 0)
        return cached_boot_epoch__;
    struct rtc_raw_time t;
    rtc_read_utc(&t);
    int full_year = (int)t.century_ * 100 + (int)t.year_;
    static const int days_before_month__[13] =
        {
            0, 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    u64 days = 0;
    for (int y = 1970; y < full_year; y++)
        days += is_leap_year(y) ? 366ULL : 365ULL;
    if (t.month_ >= 1 && t.month_ <= 12)
    {
        days += (u64)days_before_month__[t.month_];
        if (t.month_ > 2 && is_leap_year(full_year))
            days += 1ULL;
    }
    if (t.day_ >= 1)
        days += (u64)(t.day_ - 1);
    u64 secs = days * 86400ULL + (u64)t.hour_ * 3600ULL + (u64)t.minute_ * 60ULL + t.second_;
    u64 current_sec_offset = tsc__fetch_ns() / 1000000000ULL;
    cached_boot_epoch__ = (secs >= current_sec_offset) ? (secs - current_sec_offset) : secs;
    return cached_boot_epoch__;
}
u64 sys_time__fetch_boot_epoch_secs(void)
{
    return fetch_boot_epoch_secs();
}
u64 sys_clock_gettime_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int clk_id = (int)arg1;
    void *user_tp = (void *)arg2;
    if (!user_tp)
        return (u64)-err_fault;
    struct kernel_timespec ts;
    u64 nanos = tsc__fetch_ns();
    if (clk_id == 1)
    {
        ts.tv_sec_ = (i64)(nanos / 1000000000ULL);
        ts.tv_nsec_ = (i64)(nanos % 1000000000ULL);
    }
    else if (clk_id == 0)
    {
        u64 epoch_base = fetch_boot_epoch_secs();
        ts.tv_sec_ = (i64)(epoch_base + (nanos / 1000000000ULL));
        ts.tv_nsec_ = (i64)(nanos % 1000000000ULL);
    }
    else
    {
        return (u64)-err_inval;
    }
    if (uaccess__to_user(user_tp, &ts, sizeof(ts)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_nanosleep_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    const void *user_req = (const void *)arg1;
    void *user_rem = (void *)arg2;
    if (!user_req)
        return (u64)-err_fault;
    struct kernel_timespec req;
    if (uaccess__from_user(&req, user_req, sizeof(req)) != 0)
        return (u64)-err_fault;
    if (req.tv_sec_ < 0 || req.tv_nsec_ < 0 || req.tv_nsec_ >= 1000000000LL)
        return (u64)-err_inval;
    u64 total_ns = ((u64)req.tv_sec_ * 1000000000ULL) + (u64)req.tv_nsec_;
    if (total_ns < 4000000ULL)
    {
        tsc__delay_ns(total_ns);
    }
    else
    {
        u32 ms = (u32)(total_ns / 1000000ULL);
        task__sleep(ms);
        u64 rem_ns = total_ns % 1000000ULL;
        if (rem_ns > 0)
            tsc__delay_ns(rem_ns);
    }
    if (user_rem)
    {
        struct kernel_timespec zero_rem = {0, 0};
        uaccess__to_user(user_rem, &zero_rem, sizeof(zero_rem));
    }
    return 0;
}
u64 sys_sleep_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    task__sleep((u32)arg1);
    return 0;
}
static void refresh_tz_config(void)
{
    int fd = vfs__open("/System/Configuration/timezone.conf", 0);
    if (fd < 0)
        fd = vfs__open("/System/Configuration/drivers.ini", 0);
    if (fd < 0)
        return;
    char buf[256];
    int n = vfs__read(fd, (u8 *)buf, (int)sizeof(buf) - 1);
    vfs__close(fd);
    if (n <= 0)
        return;
    buf[n] = '\0';
    char *p = strstr(buf, "offset=");
    if (!p)
        p = strstr(buf, "offset =");
    if (!p)
        p = strstr(buf, "default_offset=");
    if (!p)
        p = strstr(buf, "default_offset =");
    if (!p)
        return;
    while (*p && *p != '=')
        p++;
    if (*p == '=')
        p++;
    while (*p == ' ' || *p == '\t')
        p++;
    int sign = 1;
    if (*p == '+')
    {
        sign = 1;
        p++;
    }
    else if (*p == '-')
    {
        sign = -1;
        p++;
    }
    int val = 0;
    while (*p >= '0' && *p <= '9')
    {
        val = val * 10 + (*p - '0');
        p++;
    }
    val *= sign;
    if (val >= -12 && val <= 14)
        sys_tz_offset__ = val;
}
void rtc__fetch_info(u32 out_info[8])
{
    if (!out_info)
        return;
    if (timer_ticks__ - last_tz_refresh_tick__ >= 20 || last_tz_refresh_tick__ == 0)
    {
        last_tz_refresh_tick__ = timer_ticks__;
        refresh_tz_config();
    }
    struct rtc_raw_time t;
    rtc_read_utc(&t);
    u32 full_year = (u32)t.century_ * 100U + (u32)t.year_;
    int local_hour = (int)t.hour_ + sys_tz_offset__;
    int local_day = (int)t.day_;
    int local_month = (int)t.month_;
    int local_year = (int)full_year;
    static const int days_in_month__[] =
        {
            0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (local_hour >= 24)
    {
        local_hour -= 24;
        local_day++;
        int max_d = (local_month >= 1 && local_month <= 12) ? days_in_month__[local_month] : 31;
        if (local_month == 2 && is_leap_year(local_year))
            max_d = 29;
        if (local_day > max_d)
        {
            local_day = 1;
            local_month++;
            if (local_month > 12)
            {
                local_month = 1;
                local_year++;
            }
        }
    }
    else if (local_hour < 0)
    {
        local_hour += 24;
        local_day--;
        if (local_day < 1)
        {
            local_month--;
            if (local_month < 1)
            {
                local_month = 12;
                local_year--;
            }
            int max_d = days_in_month__[local_month];
            if (local_month == 2 && is_leap_year(local_year))
                max_d = 29;
            local_day = max_d;
        }
    }
    out_info[0] = (u32)local_year;
    out_info[1] = (u32)local_month;
    out_info[2] = (u32)local_day;
    out_info[3] = (u32)local_hour;
    out_info[4] = t.minute_;
    out_info[5] = t.second_;
    out_info[6] = t.hour_;
    out_info[7] = (u32)sys_tz_offset__;
}
u64 sys_rtc_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    u32 *user_info = (u32 *)arg1;
    if (!user_info)
        return 0;
    u32 kinfo[8];
    rtc__fetch_info(kinfo);
    if (uaccess__to_user(user_info, kinfo, sizeof(kinfo)) != 0)
        return 0;
    return 1;
}

// end