// libgen.c
// last updated: 06/12/2026
#include <libgen.h>
#include <string.h>
#include <triesta_types.h>
static bool is_sep(char c)
{
    return c == '/' || c == '\\';
}
static usize drive_prefix_len(const char *s)
{
    if (!s || !s[0])
        return 0;
    if (((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z')) && s[1] == ':')
        return 2;
    if (s[0] == '_')
    {
        usize i = 1;
        while (s[i] >= '0' && s[i] <= '9' && i < 10)
            i++;
        if (i > 1 && ((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z')) && s[i + 1] == ':')
            return i + 2;
    }
    return 0;
}
char *basename(char *path)
{
    static char dot__[] = ".";
    static char slash__[] = "/";
    if (!path || path[0] == '\0')
        return dot__;
    usize pfx = drive_prefix_len(path);
    char *body = path + pfx;
    if (body[0] == '\0')
        return dot__;
    usize len = strlen(body);
    while (len > 1 && is_sep(body[len - 1]))
        body[--len] = '\0';
    if (len == 1 && is_sep(body[0]))
        return slash__;
    for (usize i = len; i > 0; i--)
    {
        if (is_sep(body[i - 1]))
            return body + i;
    }
    return body;
}
char *dirname(char *path)
{
    static char dot__[] = ".";
    static char slash__[] = "/";
    if (!path || path[0] == '\0')
        return dot__;
    usize pfx = drive_prefix_len(path);
    char *body = path + pfx;
    if (body[0] == '\0')
        return path;
    usize len = strlen(body);
    while (len > 1 && is_sep(body[len - 1]))
        len--;
    if (len == 1 && is_sep(body[0]))
    {
        if (pfx > 0)
        {
            body[1] = '\0';
            return path;
        }
        return slash__;
    }
    while (len > 0 && !is_sep(body[len - 1]))
        len--;
    if (len == 0)
    {
        if (pfx > 0)
        {
            body[0] = '\0';
            return path;
        }
        return dot__;
    }
    while (len > 1 && is_sep(body[len - 1]))
        len--;
    body[len] = '\0';
    return path;
}

// end