// libgen.c
// last updated: 17/11/2026
#include <libgen.h>
#include <string.h>
#include <triesta_types.h>
static bool is_sep(char c)
{
    return c == '/' || c == '\\';
}
char *basename(char *path)
{
    static char dot__[] = ".";
    static char slash__[] = "/";
    if (!path || path[0] == '\0')
        return dot__;
    usize len = strlen(path);
    while (len > 1 && is_sep(path[len - 1]))
        path[--len] = '\0';
    if (len == 1 && is_sep(path[0]))
        return slash__;
    for (usize i = len; i > 0; i--)
    {
        if (is_sep(path[i - 1]))
            return path + i;
    }
    return path;
}
char *dirname(char *path)
{
    static char dot__[] = ".";
    static char slash__[] = "/";
    if (!path || path[0] == '\0')
        return dot__;
    usize len = strlen(path);
    while (len > 1 && is_sep(path[len - 1]))
        len--;
    if (len == 1 && is_sep(path[0]))
        return slash__;
    while (len > 0 && !is_sep(path[len - 1]))
        len--;
    if (len == 0)
        return dot__;
    while (len > 1 && is_sep(path[len - 1]))
        len--;
    path[len] = '\0';
    return path;
}

// end