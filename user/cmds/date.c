// date.c
// last updated: 27/12/2026
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <triesta_types.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static void format_date_str(const char *fmt, time_t now, const struct tm *tmv)
{
    char out[1024];
    usize o = 0;
    for (usize i = 0; fmt[i] && o + 1 < sizeof(out); i++)
    {
        if (fmt[i] == '%' && fmt[i + 1] == 's')
        {
            o += (usize)snprintf(out + o, sizeof(out) - o, "%lld", (long long)now);
            i++;
        }
        else if (fmt[i] == '%' && fmt[i + 1] == 'N')
        {
            o += (usize)snprintf(out + o, sizeof(out) - o, "000000000");
            i++;
        }
        else if (fmt[i] == '%' && fmt[i + 1] != '\0')
        {
            char spec[4] = {'%', fmt[i + 1], '\0', '\0'};
            char tmp[128];
            usize n = strftime(tmp, sizeof(tmp), spec, tmv);
            if (n > 0)
            {
                if (o + n >= sizeof(out))
                    n = sizeof(out) - 1 - o;
                memcpy(out + o, tmp, n);
                o += n;
            }
            else if (o + 2 < sizeof(out))
            {
                out[o++] = '%';
                out[o++] = fmt[i + 1];
            }
            i++;
        }
        else
        {
            out[o++] = fmt[i];
        }
    }
    out[o] = '\0';
    printf("%s\n", out);
}
int main(int argc, char **argv)
{
    bool is_short = false;
    bool is_utc = false;
    const char *fmt = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-t") == 0)
            is_short = true;
        else if (strcmp(argv[i], "-u") == 0 || strcmp(argv[i], "--utc") == 0 || strcmp(argv[i], "--universal") == 0)
            is_utc = true;
        else if (argv[i][0] == '+')
            fmt = argv[i] + 1;
        else if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"date [options] [+FORMAT]"};
            static const struct cmd_opt_doc opts[] = {
                {"-t", "display date in short format"},
                {"-u, --utc", "display time in UTC"},
                {"+FORMAT", "format output using strftime specifiers and %s"},
                {"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"date", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
    }
    if (fmt)
    {
        time_t now = time(NULL);
        struct tm tmv;
        struct tm *res = is_utc ? gmtime_r(&now, &tmv) : localtime_r(&now, &tmv);
        if (!res)
        {
            memset(&tmv, 0, sizeof(tmv));
            res = &tmv;
        }
        format_date_str(fmt, now, res);
        return 0;
    }
    struct rtc_time t;
    if (!getdate(&t))
    {
        cmd__err("date", "could not read RTC");
        return 1;
    }
    int m = t.month;
    int y = t.year;
    if (m < 3)
    {
        m += 12;
        y -= 1;
    }
    int k = y % 100;
    int j = y / 100;
    int h = (t.day + (13 * (m + 1)) / 5 + k + (k / 4) + (j / 4) + (5 * j)) % 7;
    static const char *days[] = {"Sat", "Sun", "Mon", "Tue", "Wed", "Thu", "Fri"};
    static const char *months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const char *day_str = days[h];
    const char *month_str = (t.month >= 1 && t.month <= 12) ? months[t.month - 1] : "???";
    if (is_short)
    {
        printf("%s %02d/%02d/%04d\n", day_str, t.month, t.day, t.year);
        cmd__tty_gap();
        return 0;
    }
    printf("date: %s %s %02d %04d\n", day_str, month_str, t.day, t.year);
    printf("time: %02d:%02d:%02d\n\n", t.hour, t.minute, t.second);
    return 0;
}

// end