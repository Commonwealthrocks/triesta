// fnmatch.c
// last updated: 28/11/2026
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
static int fnmatch_rec(const char *p, const char *s, int flags, bool at_start)
{
    while (*p)
    {
        char c = *p;
        if (c == '*')
        {
            while (*p == '*')
                p++;
            if ((flags & FNM_PERIOD) && *s == '.' && (at_start || ((flags & FNM_PATHNAME) && s[-1] == '/')))
                return FNM_NOMATCH;
            if (*p == '\0')
            {
                if (flags & FNM_PATHNAME)
                {
                    for (const char *t = s; *t; t++)
                    {
                        if (*t == '/')
                            return FNM_NOMATCH;
                    }
                }
                return 0;
            }
            for (const char *t = s;; t++)
            {
                if (fnmatch_rec(p, t, flags, at_start && t == s) == 0)
                    return 0;
                if (*t == '\0')
                    break;
                if ((flags & FNM_PATHNAME) && *t == '/')
                    break;
            }
            return FNM_NOMATCH;
        }
        if (c == '?')
        {
            if (*s == '\0')
                return FNM_NOMATCH;
            if ((flags & FNM_PATHNAME) && *s == '/')
                return FNM_NOMATCH;
            if ((flags & FNM_PERIOD) && *s == '.' && (at_start || ((flags & FNM_PATHNAME) && s[-1] == '/')))
                return FNM_NOMATCH;
            p++;
            s++;
            at_start = false;
            continue;
        }
        if (c == '[')
        {
            if (*s == '\0')
                return FNM_NOMATCH;
            if ((flags & FNM_PATHNAME) && *s == '/')
                return FNM_NOMATCH;
            if ((flags & FNM_PERIOD) && *s == '.' && (at_start || ((flags & FNM_PATHNAME) && s[-1] == '/')))
                return FNM_NOMATCH;
            const char *next_p = p;
            int r = match_bracket(&next_p, (unsigned char)*s, flags);
            if (r == 1)
            {
                p = next_p;
                s++;
                at_start = false;
                continue;
            }
            if (r == 0)
                return FNM_NOMATCH;
        }
        if (c == '\\' && !(flags & FNM_NOESCAPE))
        {
            if (p[1])
                c = *++p;
        }
        if (*s == '\0')
            return FNM_NOMATCH;
        if (fold_char((unsigned char)c, flags) != fold_char((unsigned char)*s, flags))
            return FNM_NOMATCH;
        p++;
        s++;
        at_start = false;
    }
    if (*s == '\0')
        return 0;
    if ((flags & FNM_LEADING_DIR) && *s == '/')
        return 0;
    return FNM_NOMATCH;
}
int fnmatch(const char *pattern, const char *string, int flags)
{
    if (!pattern || !string)
        return FNM_NOMATCH;
    return fnmatch_rec(pattern, string, flags, true);
}

// end