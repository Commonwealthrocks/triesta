// stdio_scanf.c
// last updated: 17/11/2026
#include <stdio.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdlib.h>
#include <triesta_types.h>
static bool is_scan_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}
static bool can_scan_match_set(int ch, const char *pat, int pat_len, bool is_invert)
{
    bool is_found = false;
    for (int i = 0; i < pat_len; i++)
    {
        if (i + 2 < pat_len && pat[i + 1] == '-')
        {
            unsigned char lo = (unsigned char)pat[i];
            unsigned char hi = (unsigned char)pat[i + 2];
            if ((unsigned char)ch >= lo && (unsigned char)ch <= hi)
                is_found = true;
            i += 2;
        }
        else
        {
            if ((unsigned char)ch == (unsigned char)pat[i])
                is_found = true;
        }
    }
    return is_invert ? !is_found : is_found;
}
int vsscanf(const char *str, const char *format, va_list args)
{
    if (!str || !format)
        return EOF;
    const char *s = str;
    const char *f = format;
    int assigned = 0;
    int any_match_failure = 0;
    while (*f)
    {
        if (is_scan_space((unsigned char)*f))
        {
            while (is_scan_space((unsigned char)*f))
                f++;
            while (is_scan_space((unsigned char)*s))
                s++;
            continue;
        }
        if (*f != '%')
        {
            if (*s == '\0')
            {
                if (!assigned)
                    any_match_failure = 1;
                break;
            }
            if (*s != *f)
                break;
            s++;
            f++;
            continue;
        }
        f++;
        if (*f == '%')
        {
            if (*s != '%')
                break;
            s++;
            f++;
            continue;
        }
        int suppress = 0;
        if (*f == '*')
        {
            suppress = 1;
            f++;
        }
        int width = 0;
        while (*f >= '0' && *f <= '9')
        {
            width = width * 10 + (*f - '0');
            f++;
        }
        int is_long = 0;
        int is_short = 0;
        while (*f == 'l' || *f == 'h' || *f == 'z' || *f == 'j' || *f == 't')
        {
            if (*f == 'l' || *f == 'z' || *f == 'j' || *f == 't')
                is_long++;
            else if (*f == 'h')
                is_short++;
            f++;
        }
        char spec = *f++;
        if (!spec)
            break;
        if (spec == 'n')
        {
            if (!suppress)
            {
                int pos = (int)(s - str);
                if (is_long >= 2)
                    *va_arg(args, long long *) = pos;
                else if (is_long == 1)
                    *va_arg(args, long *) = pos;
                else
                    *va_arg(args, int *) = pos;
            }
            continue;
        }
        if (spec == 'c')
        {
            int cnt = (width > 0) ? width : 1;
            char *out = suppress ? NULL : va_arg(args, char *);
            int i = 0;
            for (; i < cnt && *s; i++)
            {
                if (out)
                    out[i] = *s;
                s++;
            }
            if (i < cnt)
            {
                if (!assigned)
                    any_match_failure = 1;
                break;
            }
            if (!suppress)
                assigned++;
            continue;
        }
        if (spec == '[')
        {
            int invert = 0;
            if (*f == '^')
            {
                invert = 1;
                f++;
            }
            const char *pat_start = f;
            if (*f == ']')
                f++;
            while (*f && *f != ']')
                f++;
            int pat_len = (int)(f - pat_start);
            if (*f == ']')
                f++;
            int max_w = (width > 0) ? width : 0x7FFFFFFF;
            char *out = suppress ? NULL : va_arg(args, char *);
            int n = 0;
            while (*s && n < max_w && can_scan_match_set((unsigned char)*s, pat_start, pat_len, invert))
            {
                if (out)
                    out[n] = *s;
                s++;
                n++;
            }
            if (n == 0)
            {
                if (!*s && !assigned)
                    any_match_failure = 1;
                break;
            }
            if (out)
                out[n] = '\0';
            if (!suppress)
                assigned++;
            continue;
        }
        while (is_scan_space((unsigned char)*s))
            s++;
        if (*s == '\0')
        {
            if (!assigned)
                any_match_failure = 1;
            break;
        }
        if (spec == 's')
        {
            int max_w = (width > 0) ? width : 0x7FFFFFFF;
            char *out = suppress ? NULL : va_arg(args, char *);
            int n = 0;
            while (*s && !is_scan_space((unsigned char)*s) && n < max_w)
            {
                if (out)
                    out[n] = *s;
                s++;
                n++;
            }
            if (n == 0)
                break;
            if (out)
                out[n] = '\0';
            if (!suppress)
                assigned++;
        }
        else if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'o' || spec == 'x' || spec == 'X' || spec == 'p')
        {
            int base = 10;
            if (spec == 'i' || spec == 'p')
                base = 0;
            else if (spec == 'o')
                base = 8;
            else if (spec == 'x' || spec == 'X')
                base = 16;
            if (spec == 'p')
                base = 16;
            char tmp[128];
            int max_w = (width > 0 && width < (int)sizeof(tmp) - 1) ? width : (int)sizeof(tmp) - 1;
            int n = 0;
            if (spec != 'u' && spec != 'o' && spec != 'x' && spec != 'X' && spec != 'p')
            {
                if ((*s == '+' || *s == '-') && n < max_w)
                    tmp[n++] = *s++;
            }
            if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && n + 2 <= max_w)
            {
                if (base == 0)
                    base = 16;
                tmp[n++] = *s++;
                tmp[n++] = *s++;
            }
            else if (base == 0 && s[0] == '0')
                base = 8;
            else if (base == 0)
                base = 10;
            int digits = 0;
            while (*s && n < max_w)
            {
                char c = *s;
                int v = -1;
                if (c >= '0' && c <= '9')
                    v = c - '0';
                else if (c >= 'a' && c <= 'f')
                    v = 10 + (c - 'a');
                else if (c >= 'A' && c <= 'F')
                    v = 10 + (c - 'A');
                if (v < 0 || v >= base)
                    break;
                tmp[n++] = *s++;
                digits++;
            }
            if (digits == 0)
                break;
            tmp[n] = '\0';
            if (!suppress)
            {
                if (spec == 'p')
                    *va_arg(args, void **) = (void *)(unsigned long)strtoull(tmp, NULL, 16);
                else if (spec == 'd' || spec == 'i')
                {
                    long long val = strtoll(tmp, NULL, base);
                    if (is_long >= 2)
                        *va_arg(args, long long *) = val;
                    else if (is_long == 1)
                        *va_arg(args, long *) = (long)val;
                    else if (is_short >= 2)
                        *va_arg(args, signed char *) = (signed char)val;
                    else if (is_short == 1)
                        *va_arg(args, short *) = (short)val;
                    else
                        *va_arg(args, int *) = (int)val;
                }
                else
                {
                    unsigned long long uval = strtoull(tmp, NULL, base);
                    if (is_long >= 2)
                        *va_arg(args, unsigned long long *) = uval;
                    else if (is_long == 1)
                        *va_arg(args, unsigned long *) = (unsigned long)uval;
                    else if (is_short >= 2)
                        *va_arg(args, unsigned char *) = (unsigned char)uval;
                    else if (is_short == 1)
                        *va_arg(args, unsigned short *) = (unsigned short)uval;
                    else
                        *va_arg(args, unsigned int *) = (unsigned int)uval;
                }
                assigned++;
            }
        }
        else if (spec == 'f' || spec == 'F' || spec == 'e' || spec == 'E' || spec == 'g' || spec == 'G')
        {
            char tmp[128];
            int max_w = (width > 0 && width < (int)sizeof(tmp) - 1) ? width : (int)sizeof(tmp) - 1;
            int n = 0;
            while (*s && !is_scan_space((unsigned char)*s) && n < max_w)
                tmp[n++] = *s++;
            tmp[n] = '\0';
            char *ep = NULL;
            double dval = strtod(tmp, &ep);
            if (ep == tmp)
                break;
            if (*ep != '\0')
                s -= (n - (int)(ep - tmp));
            if (!suppress)
            {
                if (is_long)
                    *va_arg(args, double *) = dval;
                else
                    *va_arg(args, float *) = (float)dval;
                assigned++;
            }
        }
        else
            break;
    }
    if (any_match_failure && assigned == 0)
        return EOF;
    return assigned;
}
int sscanf(const char *str, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = vsscanf(str, format, args);
    va_end(args);
    return ret;
}
int vfscanf(FILE *stream, const char *format, va_list args)
{
    if (!stream || !format)
        return EOF;
    char line[1024];
    if (!fgets(line, sizeof(line), stream))
        return EOF;
    return vsscanf(line, format, args);
}
int fscanf(FILE *stream, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int r = vfscanf(stream, format, args);
    va_end(args);
    return r;
}
int vscanf(const char *format, va_list args)
{
    return vfscanf(stdin, format, args);
}
int scanf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int r = vfscanf(stdin, format, args);
    va_end(args);
    return r;
}

// end