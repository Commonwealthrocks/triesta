// stdio_scanf.c
// last updated: 29/11/2026
#include <stdio.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdlib.h>
#include <triesta_types.h>
struct scan_src
{
    FILE *fp_;
    const char *str_;
    usize pos_;
    usize consumed_;
};
static int scan_getc(struct scan_src *src)
{
    if (src->fp_)
    {
        int c = fgetc(src->fp_);
        if (c != EOF)
            src->consumed_++;
        return c;
    }
    unsigned char c = (unsigned char)src->str_[src->pos_];
    if (c == '\0')
        return EOF;
    src->pos_++;
    src->consumed_++;
    return (int)c;
}
static void scan_ungetc(struct scan_src *src, int c)
{
    if (c == EOF)
        return;
    if (src->consumed_ > 0)
        src->consumed_--;
    if (src->fp_)
    {
        ungetc(c, src->fp_);
        return;
    }
    if (src->pos_ > 0)
        src->pos_--;
}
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
static int vscan_core(struct scan_src *src, const char *format, va_list args)
{
    const char *f = format;
    int assigned = 0;
    int input_failure = 0;
    while (*f)
    {
        if (is_scan_space((unsigned char)*f))
        {
            while (is_scan_space((unsigned char)*f))
                f++;
            int c;
            while ((c = scan_getc(src)) != EOF && is_scan_space(c))
            {
            }
            if (c != EOF)
                scan_ungetc(src, c);
            continue;
        }
        if (*f != '%')
        {
            int c = scan_getc(src);
            if (c == EOF)
            {
                if (!assigned)
                    input_failure = 1;
                break;
            }
            if (c != (unsigned char)*f)
            {
                scan_ungetc(src, c);
                break;
            }
            f++;
            continue;
        }
        f++;
        if (*f == '%')
        {
            int c = scan_getc(src);
            if (c == EOF)
            {
                if (!assigned)
                    input_failure = 1;
                break;
            }
            if (c != '%')
            {
                scan_ungetc(src, c);
                break;
            }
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
        while (*f == 'l' || *f == 'h' || *f == 'z' || *f == 'j' || *f == 't' || *f == 'L')
        {
            if (*f == 'l' || *f == 'z' || *f == 'j' || *f == 't' || *f == 'L')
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
                long long pos = (long long)src->consumed_;
                if (is_long >= 2)
                    *va_arg(args, long long *) = pos;
                else if (is_long == 1)
                    *va_arg(args, long *) = (long)pos;
                else if (is_short >= 2)
                    *va_arg(args, signed char *) = (signed char)pos;
                else if (is_short == 1)
                    *va_arg(args, short *) = (short)pos;
                else
                    *va_arg(args, int *) = (int)pos;
            }
            continue;
        }
        if (spec == 'c')
        {
            int cnt = (width > 0) ? width : 1;
            char *out = suppress ? NULL : va_arg(args, char *);
            int i = 0;
            for (; i < cnt; i++)
            {
                int c = scan_getc(src);
                if (c == EOF)
                    break;
                if (out)
                    out[i] = (char)c;
            }
            if (i < cnt)
            {
                if (!assigned)
                    input_failure = 1;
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
            int last_c = EOF;
            while (n < max_w)
            {
                last_c = scan_getc(src);
                if (last_c == EOF)
                    break;
                if (!can_scan_match_set(last_c, pat_start, pat_len, invert))
                {
                    scan_ungetc(src, last_c);
                    break;
                }
                if (out)
                    out[n] = (char)last_c;
                n++;
            }
            if (n == 0)
            {
                if (last_c == EOF && !assigned)
                    input_failure = 1;
                break;
            }
            if (out)
                out[n] = '\0';
            if (!suppress)
                assigned++;
            continue;
        }
        int first_c;
        while ((first_c = scan_getc(src)) != EOF && is_scan_space(first_c))
        {
        }
        if (first_c == EOF)
        {
            if (!assigned)
                input_failure = 1;
            break;
        }
        scan_ungetc(src, first_c);
        if (spec == 's')
        {
            int max_w = (width > 0) ? width : 0x7FFFFFFF;
            char *out = suppress ? NULL : va_arg(args, char *);
            int n = 0;
            while (n < max_w)
            {
                int c = scan_getc(src);
                if (c == EOF)
                    break;
                if (is_scan_space(c))
                {
                    scan_ungetc(src, c);
                    break;
                }
                if (out)
                    out[n] = (char)c;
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
            if (spec == 'i')
                base = 0;
            else if (spec == 'o')
                base = 8;
            else if (spec == 'x' || spec == 'X' || spec == 'p')
                base = 16;
            char tmp[128];
            int max_w = (width > 0 && width < (int)sizeof(tmp) - 1) ? width : (int)sizeof(tmp) - 1;
            int n = 0;
            int c = scan_getc(src);
            if ((c == '+' || c == '-') && n < max_w)
            {
                tmp[n++] = (char)c;
                c = (n < max_w) ? scan_getc(src) : EOF;
            }
            int digits = 0;
            if ((base == 0 || base == 16) && c == '0' && n < max_w)
            {
                tmp[n++] = '0';
                digits++;
                int c2 = (n < max_w) ? scan_getc(src) : EOF;
                if ((c2 == 'x' || c2 == 'X') && n < max_w)
                {
                    if (base == 0)
                        base = 16;
                    tmp[n++] = (char)c2;
                    digits = 0;
                    c = (n < max_w) ? scan_getc(src) : EOF;
                }
                else
                {
                    if (base == 0)
                        base = 8;
                    c = c2;
                }
            }
            else if (base == 0)
            {
                base = 10;
            }
            while (c != EOF)
            {
                int v = -1;
                if (c >= '0' && c <= '9')
                    v = c - '0';
                else if (c >= 'a' && c <= 'f')
                    v = 10 + (c - 'a');
                else if (c >= 'A' && c <= 'F')
                    v = 10 + (c - 'A');
                if (v < 0 || v >= base)
                {
                    scan_ungetc(src, c);
                    break;
                }
                tmp[n++] = (char)c;
                digits++;
                if (n >= max_w)
                    break;
                c = scan_getc(src);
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
        else if (spec == 'f' || spec == 'F' || spec == 'e' || spec == 'E' || spec == 'g' || spec == 'G' || spec == 'a' || spec == 'A')
        {
            char tmp[128];
            int max_w = (width > 0 && width < (int)sizeof(tmp) - 1) ? width : (int)sizeof(tmp) - 1;
            int n = 0;
            int c = scan_getc(src);
            if ((c == '+' || c == '-') && n < max_w)
            {
                tmp[n++] = (char)c;
                c = (n < max_w) ? scan_getc(src) : EOF;
            }
            bool seen_dot = false;
            bool seen_exp = false;
            bool allow_exp_sign = false;
            while (c != EOF)
            {
                bool take = false;
                if (c >= '0' && c <= '9')
                {
                    take = true;
                    allow_exp_sign = false;
                }
                else if (c == '.' && !seen_dot && !seen_exp)
                {
                    take = true;
                    seen_dot = true;
                    allow_exp_sign = false;
                }
                else if ((c == 'e' || c == 'E') && !seen_exp && n > 0)
                {
                    take = true;
                    seen_exp = true;
                    allow_exp_sign = true;
                }
                else if ((c == '+' || c == '-') && allow_exp_sign)
                {
                    take = true;
                    allow_exp_sign = false;
                }
                if (!take)
                {
                    scan_ungetc(src, c);
                    break;
                }
                tmp[n++] = (char)c;
                if (n >= max_w)
                    break;
                c = scan_getc(src);
            }
            tmp[n] = '\0';
            char *ep = NULL;
            double dval = strtod(tmp, &ep);
            if (ep == tmp)
                break;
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
    if (input_failure && assigned == 0)
        return EOF;
    return assigned;
}
int vsscanf(const char *str, const char *format, va_list args)
{
    if (!str || !format)
        return EOF;
    struct scan_src src = {NULL, str, 0, 0};
    return vscan_core(&src, format, args);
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
    struct scan_src src = {stream, NULL, 0, 0};
    return vscan_core(&src, format, args);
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