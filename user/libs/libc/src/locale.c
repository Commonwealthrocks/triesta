// locale.c
// last updated: 17/11/2026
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

// end