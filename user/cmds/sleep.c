// sleep.c
// last updated: 17/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_help(void)
{
    printf("Usage: sleep <number>[suffix]\n");
    printf("Pause for NUMBER units of time.\n\n");
    printf("Suffix may be:\n");
    printf("  s    seconds (default)\n");
    printf("  ms   milliseconds\n");
    printf("  m    minutes\n");
    printf("  h    hours\n\n");
    printf("Supports decimal values (e.g., sleep 0.5 or sleep 250ms).\n\n");
    printf("Options:\n");
    printf("  -h, --help, /?       display this help and exit\n\n");
}
int main(int argc, char **argv)
{
    if (argc < 2)
    {
        printf("sleep: missing operand\n");
        printf("Try 'sleep --help' or 'sleep /?' for more information.\n");
        return 1;
    }
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
    }
    const char *str = argv[1];
    int len = (int)strlen(str);
    i64 unit_mult = 1000000000LL;
    if (len >= 2 && (str[len - 2] == 'm' || str[len - 2] == 'M') && (str[len - 1] == 's' || str[len - 1] == 'S'))
    {
        unit_mult = 1000000LL;
        len -= 2;
    }
    else if (len >= 1 && (str[len - 1] == 's' || str[len - 1] == 'S'))
    {
        unit_mult = 1000000000LL;
        len -= 1;
    }
    else if (len >= 1 && (str[len - 1] == 'm' || str[len - 1] == 'M'))
    {
        unit_mult = 60000000000LL;
        len -= 1;
    }
    else if (len >= 1 && (str[len - 1] == 'h' || str[len - 1] == 'H'))
    {
        unit_mult = 3600000000000LL;
        len -= 1;
    }
    char clean_num[64];
    if (len >= (int)sizeof(clean_num))
        len = (int)sizeof(clean_num) - 1;
    memcpy(clean_num, str, (usize)len);
    clean_num[len] = '\0';
    char *dot = strchr(clean_num, '.');
    i64 int_part = 0;
    i64 frac_nanos = 0;
    if (dot)
    {
        *dot = '\0';
        int_part = atoll(clean_num);
        char *frac = dot + 1;
        i64 frac_val = 0;
        i64 frac_div = 1;
        for (int i = 0; frac[i] >= '0' && frac[i] <= '9' && i < 9; i++)
        {
            frac_val = frac_val * 10 + (frac[i] - '0');
            frac_div *= 10;
        }
        if (frac_div > 1)
            frac_nanos = (frac_val * unit_mult) / frac_div;
    }
    else
        int_part = atoll(clean_num);
    i64 total_nanos = (int_part * unit_mult) + frac_nanos;
    if (total_nanos < 0)
        total_nanos = 0;
    struct timespec req;
    req.tv_sec = (time_t)(total_nanos / 1000000000LL);
    req.tv_nsec = total_nanos % 1000000000LL;
    nanosleep(&req, NULL);
    return 0;
}

// end