// date.c
// last updated: 17/11/2026
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <triesta_types.h>
int main(int argc, char **argv)
{
    bool is_short = false;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "/t") == 0 || strcmp(argv[i], "/T") == 0)
            is_short = true;
        else if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/h") == 0)
        {
            printf("usage: date [options]\n\n");
            printf("Options:\n");
            printf("  -t, /t          Display date in short format\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
    }
    struct rtc_time t;
    if (!getdate(&t))
    {
        printf("\033[31mdate:\033[0m Could not read real time clock.\n\n");
        return 1;
    }
    // Zeller's congruence for day of week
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
        return 0;
    }
    printf("\n");
    printf(" \033[36mDate:\033[0m %s %s %02d %04d\n", day_str, month_str, t.day, t.year);
    printf(" \033[32mTime:\033[0m %02d:%02d:%02d\n\n", t.hour, t.minute, t.second);
    return 0;
}

// end