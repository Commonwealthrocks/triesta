// fnmatch.c
// last updated: 30/11/2026
#include <fnmatch.h>
#include <stdbool.h>
#include <stddef.h>
static unsigned char fold_char(unsigned char c, int flags)
{
    if ((flags & FNM_CASEFOLD) && c >= 'A' && c <= 'Z')
        return (unsigned char)(c + ('a' - 'A'));
    return c;
}
static int match_bracket(const char **pat_io, unsigned char sc, int flags)
{
    const char *p = *pat_io + 1;
    bool neg = false;
    if (*p == '!' || *p == '^')
    {
        neg = true;
        p++;
    }
    unsigned char target = fold_char(sc, flags);
    bool matched = false;
    bool first = true;
    while (*p && (*p != ']' || first))
    {
        first = false;
        unsigned char lo = (unsigned char)*p++;
        if (lo == '\\' && !(flags & FNM_NOESCAPE) && *p)
            lo = (unsigned char)*p++;
        if (*p == '-' && p[1] && p[1] != ']')
        {
            p++;
            unsigned char hi = (unsigned char)*p++;
            if (hi == '\\' && !(flags & FNM_NOESCAPE) && *p)
                hi = (unsigned char)*p++;
            unsigned char flo = fold_char(lo, flags);
            unsigned char fhi = fold_char(hi, flags);
            if (flo <= target && target <= fhi)
                matched = true;
        }
        else if (fold_char(lo, flags) == target)
        {
            matched = true;
        }
    }
    if (*p != ']')
        return -1;
    *pat_io = p + 1;
    return (neg ? !matched : matched) ? 1 : 0;
}
static bool is_period_blocked(const char *s, const char *s_base, int flags)
{
    if (!(flags & FNM_PERIOD) || *s != '.')
        return false;
    if (s == s_base)
        return true;
    return (flags & FNM_PATHNAME) && s[-1] == '/';
}
static int fnmatch_iter(const char *p, const char *s, const char *s_base, int flags)
{
    const char *star_p = NULL;
    const char *star_s = NULL;
    while (*s)
    {
        unsigned char c = (unsigned char)*p;
        if (c == '*')
        {
            while (*p == '*')
                p++;
            if (is_period_blocked(s, s_base, flags))
                return FNM_NOMATCH;
            star_p = p;
            star_s = s;
            continue;
        }
        bool matched = false;
        if (c == '?')
        {
            if (!((flags & FNM_PATHNAME) && *s == '/') && !is_period_blocked(s, s_base, flags))
            {
                p++;
                s++;
                matched = true;
            }
        }
        else if (c == '[')
        {
            if (!((flags & FNM_PATHNAME) && *s == '/') && !is_period_blocked(s, s_base, flags))
            {
                const char *next_p = p;
                int r = match_bracket(&next_p, (unsigned char)*s, flags);
                if (r == 1)
                {
                    p = next_p;
                    s++;
                    matched = true;
                }
                else if (r < 0)
                {
                    if (fold_char((unsigned char)'[', flags) == fold_char((unsigned char)*s, flags))
                    {
                        p++;
                        s++;
                        matched = true;
                    }
                }
            }
        }
        else if (c != '\0')
        {
            const char *np = p;
            unsigned char mc = c;
            if (mc == '\\' && !(flags & FNM_NOESCAPE) && np[1])
            {
                np++;
                mc = (unsigned char)*np;
            }
            if (fold_char(mc, flags) == fold_char((unsigned char)*s, flags))
            {
                p = np + 1;
                s++;
                matched = true;
            }
        }
        if (matched)
            continue;
        if ((flags & FNM_LEADING_DIR) && *p == '\0' && *s == '/')
            return 0;
        if (!star_p)
            return FNM_NOMATCH;
        if ((flags & FNM_PATHNAME) && *star_s == '/')
            return FNM_NOMATCH;
        star_s++;
        s = star_s;
        p = star_p;
    }
    while (*p == '*')
        p++;
    if (*p == '\0')
        return 0;
    return FNM_NOMATCH;
}
int fnmatch(const char *pattern, const char *string, int flags)
{
    if (!pattern || !string)
        return FNM_NOMATCH;
    return fnmatch_iter(pattern, string, string, flags);
}

// end