// locale.c
// last updated: 26/12/2026
#include <langinfo.h>
#include <locale.h>
#include <string.h>
static struct lconv c_lconv__ = {
    ".", "", "", "", "", "", "", "", "", "",
    127, 127, 127, 127, 127, 127, 127, 127};
char *setlocale(int category, const char *locale)
{
    (void)category;
    if (!locale || locale[0] == '\0' || strcmp(locale, "C") == 0 || strcmp(locale, "POSIX") == 0)
        return "C";
    return NULL;
}
struct lconv *localeconv(void)
{
    return &c_lconv__;
}
int isblank(int c)
{
    return c == ' ' || c == '\t';
}
char *nl_langinfo(nl_item item)
{
    static char *const days[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static char *const abdays[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static char *const mons[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    static char *const abmons[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (item >= DAY_1 && item <= DAY_7)
        return days[item - DAY_1];
    if (item >= ABDAY_1 && item <= ABDAY_7)
        return abdays[item - ABDAY_1];
    if (item >= MON_1 && item <= MON_12)
        return mons[item - MON_1];
    if (item >= ABMON_1 && item <= ABMON_12)
        return abmons[item - ABMON_1];
    if (item >= ALTMON_1 && item <= ALTMON_12)
        return mons[item - ALTMON_1];
    switch (item)
    {
    case CODESET:
        return "UTF-8";
    case D_T_FMT:
        return "%a %b %e %H:%M:%S %Y";
    case D_FMT:
        return "%m/%d/%y";
    case T_FMT:
        return "%H:%M:%S";
    case T_FMT_AMPM:
        return "%I:%M:%S %p";
    case AM_STR:
        return "AM";
    case PM_STR:
        return "PM";
    case RADIXCHAR:
        return ".";
    case YESEXPR:
        return "^[yY]";
    case NOEXPR:
        return "^[nN]";
    default:
        return "";
    }
}

// end