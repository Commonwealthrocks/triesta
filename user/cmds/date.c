// date.c
// last updated: 04/12/2026
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <triesta_types.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
int main(int argc, char **argv)
{
    bool is_short = false;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-t") == 0 || cmd__match_slash_ci(argv[i], "t"))
            is_short = true;
        else if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"date [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-t, /t, /T", "display date in short format"},
                {"-h, --help, /?, /h", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"date", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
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