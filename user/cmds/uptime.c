// uptime.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <time.h>
static void print_usage(void)
{
    static const char *const usage[] = {"uptime [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"-p, --pretty", "show uptime in human-readable format"},
        {"-s, --since", "system up since, in yyyy-mm-dd HH:MM:SS format"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"uptime", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool is_pretty = false;
    bool is_since = false;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_usage();
            return 0;
        }
        if (strcmp(arg, "-p") == 0 || strcmp(arg, "--pretty") == 0)
        {
            is_pretty = true;
            continue;
        }
        if (strcmp(arg, "-s") == 0 || strcmp(arg, "--since") == 0)
        {
            is_since = true;
            continue;
        }
        cmd__err_line("uptime", "invalid option -- '%s'", arg);
        return 1;
    }
    struct timespec mono;
    if (clock_gettime(CLOCK_MONOTONIC, &mono) != 0)
    {
        mono.tv_sec = 0;
        mono.tv_nsec = 0;
    }
    u64 up_sec = (mono.tv_sec > 0) ? (u64)mono.tv_sec : 0;
    time_t now = time(NULL);
    if (is_since)
    {
        time_t boot_t = (now > (time_t)up_sec) ? (now - (time_t)up_sec) : 0;
        struct tm *bt = localtime(&boot_t);
        if (bt)
            printf("%04d-%02d-%02d %02d:%02d:%02d\n",
                   bt->tm_year + 1900, bt->tm_mon + 1, bt->tm_mday,
                   bt->tm_hour, bt->tm_min, bt->tm_sec);
        else
            printf("1970-01-01 00:00:00\n");
        return 0;
    }
    u64 days = up_sec / 86400;
    u64 hours = (up_sec % 86400) / 3600;
    u64 mins = (up_sec % 3600) / 60;
    if (is_pretty)
    {
        printf("up ");
        bool has_prev = false;
        if (days > 0)
        {
            printf("%llu %s", (unsigned long long)days, (days == 1) ? "day" : "days");
            has_prev = true;
        }
        if (hours > 0)
        {
            printf("%s%llu %s", has_prev ? ", " : "", (unsigned long long)hours, (hours == 1) ? "hour" : "hours");
            has_prev = true;
        }
        if (mins > 0 || !has_prev)
            printf("%s%llu %s", has_prev ? ", " : "", (unsigned long long)mins, (mins == 1) ? "minute" : "minutes");
        putchar('\n');
        return 0;
    }
    struct tm *lt = localtime(&now);
    if (lt)
        printf(" %02d:%02d:%02d up ", lt->tm_hour, lt->tm_min, lt->tm_sec);
    else
        printf(" 00:00:00 up ");
    if (days > 0)
        printf("%llu %s, ", (unsigned long long)days, (days == 1) ? "day" : "days");
    if (hours > 0)
        printf("%2llu:%02llu", (unsigned long long)hours, (unsigned long long)mins);
    else
        printf("%llu min", (unsigned long long)mins);
    printf(",  1 user\n");
    return 0;
}

// end