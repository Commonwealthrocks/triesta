// stdio_printf.c
// last updated: 22/12/2026
#include "stdio_internal.h"
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdlib.h>
#include <unistd.h>
static int vsnprintf_core(char *str, unsigned long size, const char *format, va_list args, bool is_skip_n)
{
    if (!format)
    {
        if (str && size > 0)
            str[0] = '\0';
        return 0;
    }
    unsigned long out_idx = 0;
#define S_PUT(c)                                   \
    do                                             \
    {                                              \
        char _sput_ch = (char)(c);                 \
        if (str && size > 0 && out_idx + 1 < size) \
            str[out_idx] = _sput_ch;               \
        out_idx++;                                 \
    } while (0)
    while (*format)
    {
        if (*format == '%')
        {
            format++;
            int left_align = 0;
            int zero_pad = 0;
            int plus_sign = 0;
            int space_sign = 0;
            int alt_form = 0;
            for (;;)
            {
                if (*format == '-')
                {
                    left_align = 1;
                    format++;
                }
                else if (*format == '0')
                {
                    zero_pad = 1;
                    format++;
                }
                else if (*format == '+')
                {
                    plus_sign = 1;
                    format++;
                }
                else if (*format == ' ')
                {
                    space_sign = 1;
                    format++;
                }
                else if (*format == '#')
                {
                    alt_form = 1;
                    format++;
                }
                else
                    break;
            }
            if (left_align)
                zero_pad = 0;
            int width = 0;
            if (*format == '*')
            {
                int w = va_arg(args, int);
                if (w < 0)
                {
                    left_align = 1;
                    zero_pad = 0;
                    u32 aw = (u32)(-(i64)w);
                    width = (aw > 1048576U) ? 1048576 : (int)aw;
                }
                else
                {
                    width = (w > 1048576) ? 1048576 : w;
                }
                format++;
            }
            else
            {
                while (*format >= '0' && *format <= '9')
                {
                    if (width < 1048576)
                    {
                        width = width * 10 + (*format - '0');
                        if (width > 1048576)
                            width = 1048576;
                    }
                    format++;
                }
            }
            int has_prec = 0;
            int prec = 0;
            if (*format == '.')
            {
                has_prec = 1;
                format++;
                if (*format == '*')
                {
                    prec = va_arg(args, int);
                    if (prec < 0)
                    {
                        has_prec = 0;
                        prec = 0;
                    }
                    else if (prec > 1048576)
                    {
                        prec = 1048576;
                    }
                    format++;
                }
                else
                {
                    while (*format >= '0' && *format <= '9')
                    {
                        if (prec < 1048576)
                        {
                            prec = prec * 10 + (*format - '0');
                            if (prec > 1048576)
                                prec = 1048576;
                        }
                        format++;
                    }
                }
            }
            int is_long = 0;
            int is_short = 0;
            int is_ldbl = 0;
            while (*format == 'l' || *format == 'h' || *format == 'z' || *format == 'j' || *format == 't' || *format == 'L')
            {
                if (*format == 'l' || *format == 'z' || *format == 'j' || *format == 't')
                    is_long++;
                else if (*format == 'h')
                    is_short++;
                else if (*format == 'L')
                    is_ldbl = 1;
                format++;
            }
            if (*format == 's')
            {
                const char *s = va_arg(args, const char *);
                if (!s)
                    s = "(null)";
                int len = 0;
                while (s[len] && (!has_prec || len < prec))
                    len++;
                if (!left_align)
                {
                    while (width > len)
                    {
                        S_PUT(' ');
                        width--;
                    }
                }
                for (int k = 0; k < len; k++)
                    S_PUT(s[k]);
                if (left_align)
                {
                    while (width > len)
                    {
                        S_PUT(' ');
                        width--;
                    }
                }
            }
            else if (*format == 'd' || *format == 'i')
            {
                long long val;
                if (is_long)
                    val = va_arg(args, long long);
                else if (is_short >= 2)
                    val = (long long)(signed char)va_arg(args, int);
                else if (is_short == 1)
                    val = (long long)(short)va_arg(args, int);
                else
                    val = (long long)va_arg(args, int);
                char sign_ch = 0;
                unsigned long long uval;
                if (val < 0)
                {
                    sign_ch = '-';
                    uval = (unsigned long long)(-(val + 1)) + 1ULL;
                }
                else
                {
                    if (plus_sign)
                        sign_ch = '+';
                    else if (space_sign)
                        sign_ch = ' ';
                    uval = (unsigned long long)val;
                }
                char num_buf[32];
                int i = 0;
                if (uval == 0)
                {
                    if (!has_prec || prec > 0)
                        num_buf[i++] = '0';
                }
                else
                {
                    while (uval > 0)
                    {
                        num_buf[i++] = '0' + (uval % 10);
                        uval /= 10;
                    }
                }
                int zero_prec = (has_prec && prec > i) ? (prec - i) : 0;
                if (has_prec)
                    zero_pad = 0;
                int total_len = i + zero_prec + (sign_ch ? 1 : 0);
                if (!left_align)
                {
                    if (zero_pad)
                    {
                        if (sign_ch)
                            S_PUT(sign_ch);
                        while (width > total_len)
                        {
                            S_PUT('0');
                            width--;
                        }
                    }
                    else
                    {
                        while (width > total_len)
                        {
                            S_PUT(' ');
                            width--;
                        }
                        if (sign_ch)
                            S_PUT(sign_ch);
                    }
                }
                else
                {
                    if (sign_ch)
                        S_PUT(sign_ch);
                }
                while (zero_prec-- > 0)
                    S_PUT('0');
                while (i > 0)
                    S_PUT(num_buf[--i]);
                if (left_align)
                {
                    while (width > total_len)
                    {
                        S_PUT(' ');
                        width--;
                    }
                }
            }
            else if (*format == 'u' || *format == 'o' || *format == 'x' || *format == 'X' || *format == 'p')
            {
                int is_ptr = (*format == 'p');
                unsigned long long val;
                if (is_ptr)
                    val = (unsigned long long)va_arg(args, void *);
                else if (is_long)
                    val = va_arg(args, unsigned long long);
                else if (is_short >= 2)
                    val = (unsigned long long)(unsigned char)va_arg(args, unsigned int);
                else if (is_short == 1)
                    val = (unsigned long long)(unsigned short)va_arg(args, unsigned int);
                else
                    val = (unsigned long long)va_arg(args, unsigned int);
                unsigned long long orig_val = val;
                char num_buf[32];
                int i = 0;
                if (val == 0)
                {
                    if (!has_prec || prec > 0 || is_ptr || (alt_form && *format == 'o'))
                        num_buf[i++] = '0';
                }
                else if (*format == 'u')
                {
                    while (val > 0)
                    {
                        num_buf[i++] = '0' + (val % 10);
                        val /= 10;
                    }
                }
                else if (*format == 'o')
                {
                    while (val > 0)
                    {
                        num_buf[i++] = '0' + (val & 7);
                        val >>= 3;
                    }
                }
                else
                {
                    const char *hex = (*format == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
                    while (val > 0)
                    {
                        num_buf[i++] = hex[val & 0xF];
                        val >>= 4;
                    }
                }
                int zero_prec = (has_prec && prec > i) ? (prec - i) : 0;
                if (has_prec)
                    zero_pad = 0;
                const char *pfx = "";
                int prefix_len = 0;
                if (is_ptr)
                {
                    pfx = "0x";
                    prefix_len = 2;
                }
                else if (alt_form && orig_val != 0)
                {
                    if (*format == 'x')
                    {
                        pfx = "0x";
                        prefix_len = 2;
                    }
                    else if (*format == 'X')
                    {
                        pfx = "0X";
                        prefix_len = 2;
                    }
                    else if (*format == 'o' && zero_prec == 0)
                    {
                        pfx = "0";
                        prefix_len = 1;
                    }
                }
                int total_len = i + zero_prec + prefix_len;
                if (!left_align)
                {
                    if (zero_pad)
                    {
                        for (int pk = 0; pk < prefix_len; pk++)
                            S_PUT(pfx[pk]);
                        while (width > total_len)
                        {
                            S_PUT('0');
                            width--;
                        }
                    }
                    else
                    {
                        while (width > total_len)
                        {
                            S_PUT(' ');
                            width--;
                        }
                        for (int pk = 0; pk < prefix_len; pk++)
                            S_PUT(pfx[pk]);
                    }
                }
                else
                {
                    for (int pk = 0; pk < prefix_len; pk++)
                        S_PUT(pfx[pk]);
                }
                while (zero_prec-- > 0)
                    S_PUT('0');
                while (i > 0)
                    S_PUT(num_buf[--i]);
                if (left_align)
                {
                    while (width > total_len)
                    {
                        S_PUT(' ');
                        width--;
                    }
                }
            }
            else if (*format == 'f' || *format == 'F' || *format == 'e' || *format == 'E' || *format == 'g' || *format == 'G' || *format == 'a' || *format == 'A')
            {
                double dval = is_ldbl ? (double)va_arg(args, long double) : va_arg(args, double);
                int p = has_prec ? prec : 6;
                if (p > 18)
                    p = 18;
                union
                {
                    double d_;
                    u64 u_;
                } du;
                du.d_ = dval;
                int neg = (int)(du.u_ >> 63);
                unsigned long long abs_u = du.u_ & 0x7FFFFFFFFFFFFFFFULL;
                int upper = (*format == 'F' || *format == 'E' || *format == 'G' || *format == 'A');
                char sign_ch = 0;
                if (neg)
                    sign_ch = '-';
                else if (plus_sign)
                    sign_ch = '+';
                else if (space_sign)
                    sign_ch = ' ';
                if ((abs_u & 0x7FF0000000000000ULL) == 0x7FF0000000000000ULL)
                {
                    const char *spec = (abs_u & 0x000FFFFFFFFFFFFFULL) ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
                    int len = 3 + (sign_ch ? 1 : 0);
                    if (!left_align)
                    {
                        while (width > len)
                        {
                            S_PUT(' ');
                            width--;
                        }
                    }
                    if (sign_ch)
                        S_PUT(sign_ch);
                    for (int k = 0; k < 3; k++)
                        S_PUT(spec[k]);
                    if (left_align)
                    {
                        while (width > len)
                        {
                            S_PUT(' ');
                            width--;
                        }
                    }
                }
                else if (*format == 'a' || *format == 'A')
                {
                    const char *hex = upper ? "0123456789ABCDEF" : "0123456789abcdef";
                    u64 raw_exp = (abs_u >> 52) & 0x7FFULL;
                    u64 mant = abs_u & 0x000FFFFFFFFFFFFFULL;
                    int lead = (raw_exp == 0) ? 0 : 1;
                    int bexp = (abs_u == 0) ? 0 : ((raw_exp == 0) ? -1022 : ((int)raw_exp - 1023));
                    char fbuf[16];
                    int flen = 0;
                    for (int k = 12; k >= 0; k--)
                        fbuf[flen++] = hex[(mant >> (k * 4)) & 0xFULL];
                    if (has_prec)
                    {
                        flen = (prec > 13) ? 13 : prec;
                    }
                    else
                    {
                        while (flen > 0 && fbuf[flen - 1] == '0')
                            flen--;
                    }
                    char ebuf[12];
                    int elen = 0;
                    ebuf[elen++] = upper ? 'P' : 'p';
                    ebuf[elen++] = (bexp < 0) ? '-' : '+';
                    int ae = (bexp < 0) ? -bexp : bexp;
                    char tmp_e[8];
                    int te = 0;
                    if (ae == 0)
                        tmp_e[te++] = '0';
                    else
                    {
                        while (ae > 0)
                        {
                            tmp_e[te++] = (char)('0' + (ae % 10));
                            ae /= 10;
                        }
                    }
                    while (te > 0)
                        ebuf[elen++] = tmp_e[--te];
                    int has_dot = (flen > 0 || alt_form) ? 1 : 0;
                    int total_len = (sign_ch ? 1 : 0) + 2 + 1 + has_dot + flen + elen;
                    if (!left_align && !zero_pad)
                    {
                        while (width > total_len)
                        {
                            S_PUT(' ');
                            width--;
                        }
                    }
                    if (sign_ch)
                        S_PUT(sign_ch);
                    S_PUT('0');
                    S_PUT(upper ? 'X' : 'x');
                    if (!left_align && zero_pad)
                    {
                        while (width > total_len)
                        {
                            S_PUT('0');
                            width--;
                        }
                    }
                    S_PUT((char)('0' + lead));
                    if (has_dot)
                        S_PUT('.');
                    for (int k = 0; k < flen; k++)
                        S_PUT(fbuf[k]);
                    for (int k = 0; k < elen; k++)
                        S_PUT(ebuf[k]);
                    if (left_align)
                    {
                        while (width > total_len)
                        {
                            S_PUT(' ');
                            width--;
                        }
                    }
                }
                else
                {
                    double ax = neg ? -dval : dval;
                    int use_exp = (*format == 'e' || *format == 'E');
                    int exp10 = 0;
                    if (ax > 0.0 && (*format == 'e' || *format == 'E' || *format == 'g' || *format == 'G'))
                    {
                        double tmp = ax;
                        while (tmp >= 10.0 && exp10 < 350)
                        {
                            tmp *= 0.1;
                            exp10++;
                        }
                        while (tmp < 1.0 && exp10 > -350)
                        {
                            tmp *= 10.0;
                            exp10--;
                        }
                        if (*format == 'g' || *format == 'G')
                        {
                            int sig = (p == 0) ? 1 : p;
                            if (exp10 < -4 || exp10 >= sig)
                            {
                                use_exp = 1;
                                p = sig - 1;
                            }
                            else
                            {
                                use_exp = 0;
                                p = sig - 1 - exp10;
                                if (p < 0)
                                    p = 0;
                            }
                        }
                    }
                    else if (*format == 'g' || *format == 'G')
                    {
                        int sig = (p == 0) ? 1 : p;
                        p = sig - 1;
                    }
                    if (use_exp && ax > 0.0)
                    {
                        int e = exp10;
                        while (e > 0)
                        {
                            ax *= 0.1;
                            e--;
                        }
                        while (e < 0)
                        {
                            ax *= 10.0;
                            e++;
                        }
                    }
                    // add rounding half-ulp at digit p
                    double rnd = 0.5;
                    for (int k = 0; k < p; k++)
                        rnd *= 0.1;
                    ax += rnd;
                    if (use_exp && ax >= 10.0)
                    {
                        ax *= 0.1;
                        exp10++;
                    }
                    char int_buf[32];
                    int ilen = 0;
                    unsigned long long ipart = (ax < 1.844674407370955e19) ? (unsigned long long)ax : 0ULL;
                    double fpart = ax - (double)ipart;
                    if (ax >= 1.844674407370955e19)
                    {
                        // very large float: fall back to scientific scaling
                        int e = 0;
                        double s = ax;
                        while (s >= 10.0 && e < 350)
                        {
                            s *= 0.1;
                            e++;
                        }
                        ipart = (unsigned long long)s;
                        fpart = s - (double)ipart;
                        use_exp = 1;
                        exp10 = e;
                    }
                    if (ipart == 0)
                        int_buf[ilen++] = '0';
                    else
                    {
                        while (ipart > 0 && ilen < 31)
                        {
                            int_buf[ilen++] = (char)('0' + (ipart % 10ULL));
                            ipart /= 10ULL;
                        }
                    }
                    char frac_buf[24];
                    int flen = 0;
                    for (int k = 0; k < p && flen < 20; k++)
                    {
                        fpart *= 10.0;
                        int d = (int)fpart;
                        if (d > 9)
                            d = 9;
                        if (d < 0)
                            d = 0;
                        frac_buf[flen++] = (char)('0' + d);
                        fpart -= (double)d;
                    }
                    if ((*format == 'g' || *format == 'G') && !alt_form)
                    {
                        while (flen > 0 && frac_buf[flen - 1] == '0')
                            flen--;
                    }
                    char exp_buf[8];
                    int elen = 0;
                    if (use_exp)
                    {
                        exp_buf[elen++] = upper ? 'E' : 'e';
                        exp_buf[elen++] = (exp10 < 0) ? '-' : '+';
                        int ae = (exp10 < 0) ? -exp10 : exp10;
                        if (ae >= 100)
                        {
                            exp_buf[elen++] = (char)('0' + (ae / 100));
                            exp_buf[elen++] = (char)('0' + ((ae / 10) % 10));
                            exp_buf[elen++] = (char)('0' + (ae % 10));
                        }
                        else
                        {
                            exp_buf[elen++] = (char)('0' + (ae / 10));
                            exp_buf[elen++] = (char)('0' + (ae % 10));
                        }
                    }
                    int need_dot = (flen > 0 || alt_form) ? 1 : 0;
                    int total_len = (sign_ch ? 1 : 0) + ilen + need_dot + flen + elen;
                    if (!left_align)
                    {
                        if (zero_pad)
                        {
                            if (sign_ch)
                                S_PUT(sign_ch);
                            while (width > total_len)
                            {
                                S_PUT('0');
                                width--;
                            }
                        }
                        else
                        {
                            while (width > total_len)
                            {
                                S_PUT(' ');
                                width--;
                            }
                            if (sign_ch)
                                S_PUT(sign_ch);
                        }
                    }
                    else
                    {
                        if (sign_ch)
                            S_PUT(sign_ch);
                    }
                    while (ilen > 0)
                        S_PUT(int_buf[--ilen]);
                    if (need_dot)
                    {
                        S_PUT('.');
                        for (int k = 0; k < flen; k++)
                            S_PUT(frac_buf[k]);
                    }
                    for (int k = 0; k < elen; k++)
                        S_PUT(exp_buf[k]);
                    if (left_align)
                    {
                        while (width > total_len)
                        {
                            S_PUT(' ');
                            width--;
                        }
                    }
                }
            }
            else if (*format == 'n')
            {
                if (is_long)
                {
                    long long *p = va_arg(args, long long *);
                    if (!is_skip_n && p)
                        *p = (long long)out_idx;
                }
                else if (is_short >= 2)
                {
                    signed char *p = va_arg(args, signed char *);
                    if (!is_skip_n && p)
                        *p = (signed char)out_idx;
                }
                else if (is_short == 1)
                {
                    short *p = va_arg(args, short *);
                    if (!is_skip_n && p)
                        *p = (short)out_idx;
                }
                else
                {
                    int *p = va_arg(args, int *);
                    if (!is_skip_n && p)
                        *p = (int)out_idx;
                }
            }
            else if (*format == 'c')
            {
                char c = (char)va_arg(args, int);
                if (!left_align)
                {
                    while (width > 1)
                    {
                        S_PUT(' ');
                        width--;
                    }
                }
                S_PUT(c);
                if (left_align)
                {
                    while (width > 1)
                    {
                        S_PUT(' ');
                        width--;
                    }
                }
            }
            else if (*format == '%')
                S_PUT('%');
            else if (*format)
            {
                S_PUT('%');
                S_PUT(*format);
            }
            else
                break;
        }
        else
            S_PUT(*format);
        format++;
    }
#undef S_PUT
    if (str && size > 0)
    {
        if (out_idx < size)
            str[out_idx] = '\0';
        else
            str[size - 1] = '\0';
    }
    return (int)out_idx;
}
int vsnprintf(char *str, unsigned long size, const char *format, va_list args)
{
    return vsnprintf_core(str, size, format, args, false);
}
int vfprintf(FILE *stream, const char *format, va_list args)
{
    if (!format)
        return 0;
    struct _FILE *f = __stdio_resolve_file(stream);
    if (!f || !(f->flags_ & _F_WRITE))
        return -1;
    va_list copy;
    va_copy(copy, args);
    char stack_buf[4096];
    int len = vsnprintf_core(stack_buf, sizeof(stack_buf), format, args, false);
    if (len < 0)
    {
        va_end(copy);
        return -1;
    }
    if (len < (int)sizeof(stack_buf))
    {
        va_end(copy);
        if (len > 0 && fwrite(stack_buf, 1, (size_t)len, stream) != (size_t)len)
            return -1;
        return len;
    }
    char *dyn = (char *)malloc((unsigned long)len + 1UL);
    if (!dyn)
    {
        va_end(copy);
        errno = ENOMEM;
        return -1;
    }
    vsnprintf_core(dyn, (unsigned long)len + 1UL, format, copy, true);
    va_end(copy);
    size_t wr = fwrite(dyn, 1, (size_t)len, stream);
    free(dyn);
    return (wr == (size_t)len) ? len : -1;
}
int fprintf(FILE *stream, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = vfprintf(stream, format, args);
    va_end(args);
    return ret;
}
int vprintf(const char *format, va_list args)
{
    return vfprintf(stdout, format, args);
}
int printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = vfprintf(stdout, format, args);
    va_end(args);
    return ret;
}
int vsprintf(char *str, const char *format, va_list args)
{
    return vsnprintf(str, 0x7FFFFFFFUL, format, args);
}
int snprintf(char *str, unsigned long size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = vsnprintf(str, size, format, args);
    va_end(args);
    return ret;
}
int sprintf(char *str, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = vsnprintf(str, 0x7FFFFFFFUL, format, args);
    va_end(args);
    return ret;
}
int vasprintf(char **strp, const char *format, va_list args)
{
    if (!strp || !format)
    {
        errno = EINVAL;
        return -1;
    }
    *strp = NULL;
    va_list copy;
    va_copy(copy, args);
    int len = vsnprintf_core(NULL, 0, format, copy, true);
    va_end(copy);
    if (len < 0)
        return -1;
    char *buf = (char *)malloc((unsigned long)len + 1UL);
    if (!buf)
    {
        errno = ENOMEM;
        return -1;
    }
    int ret = vsnprintf(buf, (unsigned long)len + 1UL, format, args);
    if (ret < 0)
    {
        free(buf);
        return -1;
    }
    *strp = buf;
    return ret;
}
int asprintf(char **strp, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = vasprintf(strp, format, args);
    va_end(args);
    return ret;
}
int vdprintf(int fd, const char *format, va_list args)
{
    char *buf = NULL;
    int len = vasprintf(&buf, format, args);
    if (len < 0 || !buf)
        return -1;
    int written = 0;
    while (written < len)
    {
        ssize_t w = write(fd, buf + written, (size_t)(len - written));
        if (w < 0)
        {
            if (errno == EINTR)
                continue;
            free(buf);
            return -1;
        }
        if (w == 0)
            break;
        written += (int)w;
    }
    free(buf);
    return written;
}
int dprintf(int fd, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int ret = vdprintf(fd, format, args);
    va_end(args);
    return ret;
}

// end