// sys_time.c
// last updated: 20/12/2026
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include "posix/errno.h"
#include "arch/tsc.h"
#include "core/io.h"
#include "core/lock.h"
#include "core/serial.h"
#include "core/task.h"
#include "fs/vfs.h"
#include "dlib/ini.h"
#include "dlib/string.h"
extern volatile u64 timer_ticks__;
#define CMOS_ADDRESS 0x70
#define CMOS_DATA 0x71
int sys_tz_offset__ = 0;
struct kernel_timespec
{
    i64 tv_sec_;
    i64 tv_nsec_;
};
struct kernel_timeval
{
    i64 tv_sec_;
    i64 tv_usec_;
};
struct kernel_itimerval
{
    struct kernel_timeval it_interval_;
    struct kernel_timeval it_value_;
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
static smp_spinlock_t rtc_lock__ = SMP_SPINLOCK_INIT;
static void rtc_read_utc(struct rtc_raw_time *out)
{
    irq_flags_t rflags;
    spin_lock_irqsave(&rtc_lock__, &rflags);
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
    spin_unlock_irqrestore(&rtc_lock__, rflags);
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
    u64 cached = __atomic_load_n(&cached_boot_epoch__, __ATOMIC_ACQUIRE);
    if (cached != 0)
        return cached;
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
    u64 base = (secs >= current_sec_offset) ? (secs - current_sec_offset) : secs;
    __atomic_store_n(&cached_boot_epoch__, base, __ATOMIC_RELEASE);
    return base;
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
    u64 max_sec = ((~0ULL) - 999999999ULL) / 1000000000ULL;
    u64 sec = ((u64)req.tv_sec_ > max_sec) ? max_sec : (u64)req.tv_sec_;
    u64 total_ns = (sec * 1000000000ULL) + (u64)req.tv_nsec_;
    u64 start_ns = tsc__fetch_ns();
    if (total_ns < 4000000ULL)
    {
        tsc__delay_ns(total_ns);
    }
    else
    {
        u64 ms64 = total_ns / 1000000ULL;
        u32 ms = (ms64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (u32)ms64;
        task__sleep(ms);
        if (cur_task && task__pending_unblocked(cur_task))
        {
            if (user_rem)
            {
                u64 elapsed = tsc__fetch_ns() - start_ns;
                u64 rem = (total_ns > elapsed) ? (total_ns - elapsed) : 0ULL;
                struct kernel_timespec rem_ts;
                rem_ts.tv_sec_ = (i64)(rem / 1000000000ULL);
                rem_ts.tv_nsec_ = (i64)(rem % 1000000000ULL);
                if (uaccess__to_user(user_rem, &rem_ts, sizeof(rem_ts)) != 0)
                    return (u64)-err_fault;
            }
            return (u64)-err_intr;
        }
        u64 rem_ns = total_ns % 1000000ULL;
        if (rem_ns > 0 && ms64 <= 0xFFFFFFFFULL)
            tsc__delay_ns(rem_ns);
    }
    if (user_rem)
    {
        struct kernel_timespec zero_rem = {0, 0};
        if (uaccess__to_user(user_rem, &zero_rem, sizeof(zero_rem)) != 0)
            return (u64)-err_fault;
    }
    return 0;
}
u64 sys_sleep_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    u32 ms = (arg1 > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (u32)arg1;
    task__sleep(ms);
    return 0;
}
static bool itimer_tv_to_ns(const struct kernel_timeval *tv, u64 *out_ns)
{
    if (tv->tv_sec_ < 0 || tv->tv_usec_ < 0 || tv->tv_usec_ >= 1000000LL)
        return false;
    u64 max_sec = ((~0ULL) - 999999000ULL) / 1000000000ULL;
    u64 sec = ((u64)tv->tv_sec_ > max_sec) ? max_sec : (u64)tv->tv_sec_;
    *out_ns = (sec * 1000000000ULL) + ((u64)tv->tv_usec_ * 1000ULL);
    return true;
}
static void itimer_ns_to_tv(u64 ns, struct kernel_timeval *out)
{
    if (ns == 0)
    {
        out->tv_sec_ = 0;
        out->tv_usec_ = 0;
        return;
    }
    u64 usec = (ns + 999ULL) / 1000ULL;
    out->tv_sec_ = (i64)(usec / 1000000ULL);
    out->tv_usec_ = (i64)(usec % 1000000ULL);
}
u64 sys_setitimer_handler(u64 arg1, u64 arg2, u64 arg3)
{
    int which = (int)arg1;
    const void *user_new = (const void *)arg2;
    void *user_old = (void *)arg3;
    if (which != 0 && which != 1 && which != 2)
        return (u64)-err_inval;
    if (!cur_task || !cur_task->vm_)
        return (u64)-err_inval;
    struct kernel_itimerval knew;
    u64 val_ns = 0;
    u64 iv_ns = 0;
    bool has_new = (user_new != 0);
    if (has_new)
    {
        if (uaccess__from_user(&knew, user_new, sizeof(knew)) != 0)
            return (u64)-err_fault;
        if (!itimer_tv_to_ns(&knew.it_value_, &val_ns) ||
            !itimer_tv_to_ns(&knew.it_interval_, &iv_ns))
            return (u64)-err_inval;
    }
    struct kernel_itimerval kold;
    memset(&kold, 0, sizeof(kold));
    u64 armed_due = 0;
    if (which == 0)
    {
        struct task_vm *vm = cur_task->vm_;
        u64 now_ns = tsc__fetch_ns();
        irq_flags_t sf;
        spin_lock_irqsave(&vm->sig_lock__, &sf);
        u64 old_due = vm->itimer_real_due_ns_;
        u64 old_iv = vm->itimer_real_interval_ns_;
        u64 rem_ns = (old_due > now_ns) ? (old_due - now_ns) : 0ULL;
        itimer_ns_to_tv(rem_ns, &kold.it_value_);
        itimer_ns_to_tv(old_iv, &kold.it_interval_);
        if (has_new)
        {
            if (val_ns == 0)
            {
                vm->itimer_real_due_ns_ = 0;
                vm->itimer_real_interval_ns_ = 0;
            }
            else
            {
                u64 due = (val_ns >= (~0ULL - 1ULL - now_ns)) ? (~0ULL - 1ULL) : (now_ns + val_ns);
                if (due == 0)
                    due = 1ULL;
                vm->itimer_real_due_ns_ = due;
                vm->itimer_real_interval_ns_ = iv_ns;
                armed_due = due;
            }
        }
        spin_unlock_irqrestore(&vm->sig_lock__, sf);
        if (armed_due != 0)
            sched__arm_itimer_ns(armed_due);
    }
    if (user_old)
    {
        if (uaccess__to_user(user_old, &kold, sizeof(kold)) != 0)
            return (u64)-err_fault;
    }
    return 0;
}
u64 sys_getitimer_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int which = (int)arg1;
    void *user_curr = (void *)arg2;
    if (which != 0 && which != 1 && which != 2)
        return (u64)-err_inval;
    if (!user_curr)
        return (u64)-err_fault;
    if (!cur_task || !cur_task->vm_)
        return (u64)-err_inval;
    struct kernel_itimerval kcurr;
    memset(&kcurr, 0, sizeof(kcurr));
    if (which == 0)
    {
        struct task_vm *vm = cur_task->vm_;
        u64 now_ns = tsc__fetch_ns();
        irq_flags_t sf;
        spin_lock_irqsave(&vm->sig_lock__, &sf);
        u64 due = vm->itimer_real_due_ns_;
        u64 iv = vm->itimer_real_interval_ns_;
        spin_unlock_irqrestore(&vm->sig_lock__, sf);
        u64 rem_ns = (due > now_ns) ? (due - now_ns) : 0ULL;
        itimer_ns_to_tv(rem_ns, &kcurr.it_value_);
        itimer_ns_to_tv(iv, &kcurr.it_interval_);
    }
    if (uaccess__to_user(user_curr, &kcurr, sizeof(kcurr)) != 0)
        return (u64)-err_fault;
    return 0;
}
struct tz_parse_ctx
{
    bool is_drivers_ini_;
    bool found_;
    i32 offset_;
};
static int tz_ini_cb(void *vctx, int line, const char *sec, const char *key, const char *val, struct ini_diag *diag)
{
    struct tz_parse_ctx *ctx = (struct tz_parse_ctx *)vctx;
    if (ctx->is_drivers_ini_)
    {
        if (ini__case_eq(sec, "RTC") && ini__case_eq(key, "default_offset"))
        {
            if (!ini__parse_i32_range(val, -12, 14, &ctx->offset_))
            {
                ini__set_diag(diag, line, "invalid RTC default_offset: ", val);
                return -err_inval;
            }
            ctx->found_ = true;
        }
        return 0;
    }
    if (ini__case_eq(key, "offset"))
    {
        if (!ini__parse_i32_range(val, -12, 14, &ctx->offset_))
        {
            ini__set_diag(diag, line, "invalid timezone offset (expected -12..14): ", val);
            return -err_inval;
        }
        ctx->found_ = true;
        return 0;
    }
    if (ini__case_eq(key, "zone"))
    {
        if (!val[0])
        {
            ini__set_diag(diag, line, "empty timezone name", 0);
            return -err_inval;
        }
        return 0;
    }
    ini__set_diag(diag, line, "unknown timezone.conf key: ", key);
    return -err_inval;
}
int sys_time__reload_tz(struct ini_diag *out_diag, i32 *out_off)
{
    int fd = vfs__open("/System/Configuration/timezone.conf", 0);
    bool from_drivers = false;
    if (fd < 0)
    {
        fd = vfs__open("/System/Configuration/drivers.ini", 0);
        from_drivers = true;
    }
    if (fd < 0)
    {
        ini__set_diag(out_diag, 0, "timezone config not found", 0);
        return -err_noent;
    }
    char buf[512];
    int n = vfs__read(fd, (u8 *)buf, (int)sizeof(buf) - 1);
    vfs__close(fd);
    if (n < 0)
    {
        ini__set_diag(out_diag, 0, "failed reading timezone config", 0);
        return -err_io;
    }
    buf[n] = '\0';
    struct tz_parse_ctx ctx;
    ctx.is_drivers_ini_ = from_drivers;
    ctx.found_ = false;
    ctx.offset_ = sys_tz_offset__;
    int rc = ini__parse(buf, from_drivers, tz_ini_cb, &ctx, out_diag);
    if (rc != 0)
        return rc;
    if (!from_drivers && !ctx.found_)
    {
        ini__set_diag(out_diag, 0, "timezone.conf missing 'offset=' key", 0);
        return -err_inval;
    }
    if (ctx.found_)
        sys_tz_offset__ = ctx.offset_;
    if (out_off)
        *out_off = sys_tz_offset__;
    return 0;
}
void sys_time__init(void)
{
    struct ini_diag diag;
    if (sys_time__reload_tz(&diag, 0) != 0)
        serial__puts("kernel: invalid timezone.conf ignored (using default UTC offset)\n");
}
void rtc__fetch_info(u32 out_info[8])
{
    if (!out_info)
        return;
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
            int max_d = (local_month >= 1 && local_month <= 12) ? days_in_month__[local_month] : 31;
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