// strtol.c
// last updated: 17/11/2026
#include <inttypes.h>
#include <stdlib.h>
#include <triesta_types.h>
static u64 strto_u64(const char *nptr, char **out_endptr, int base, bool is_signed, bool *out_is_neg)
{
    const char *s = nptr;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\v' || *s == '\f')
        s++;
    bool is_neg = false;
    if (is_signed || *s == '+' || *s == '-')
    {
        if (*s == '-')
        {
            is_neg = true;
            s++;
        }
        else if (*s == '+')
            s++;
    }
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
    {
        s += 2;
        base = 16;
    }
    else if (base == 0)
        base = (s[0] == '0') ? 8 : 10;
    u64 val = 0;
    const char *digits_start = s;
    while (*s)
    {
        int d;
        if (*s >= '0' && *s <= '9')
            d = *s - '0';
        else if (*s >= 'a' && *s <= 'z')
            d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z')
            d = *s - 'A' + 10;
        else
            break;
        if (d >= base)
            break;
        val = val * (u64)base + (u64)d;
        s++;
    }
    if (out_endptr)
        *out_endptr = (char *)((s == digits_start) ? nptr : s);
    if (out_is_neg)
        *out_is_neg = is_neg;
    return val;
}
int atoi(const char *str)
{
    return (int)strtol(str, 0, 10);
}
long atol(const char *str)
{
    return strtol(str, 0, 10);
}
long long atoll(const char *str)
{
    return strtoll(str, 0, 10);
}
double atof(const char *str)
{
    return strtod(str, 0);
}
long strtol(const char *nptr, char **endptr, int base)
{
    return (long)strtoll(nptr, endptr, base);
}
unsigned long strtoul(const char *nptr, char **endptr, int base)
{
    bool is_neg = false;
    u64 v = strto_u64(nptr, endptr, base, false, &is_neg);
    return is_neg ? (unsigned long)(-(long)v) : (unsigned long)v;
}
long long strtoll(const char *nptr, char **endptr, int base)
{
    bool is_neg = false;
    u64 v = strto_u64(nptr, endptr, base, true, &is_neg);
    return is_neg ? -(long long)v : (long long)v;
}
unsigned long long strtoull(const char *nptr, char **endptr, int base)
{
    bool is_neg = false;
    u64 v = strto_u64(nptr, endptr, base, false, &is_neg);
    return is_neg ? (unsigned long long)(-(long long)v) : (unsigned long long)v;
}
intmax_t strtoimax(const char *nptr, char **endptr, int base)
{
    return (intmax_t)strtoll(nptr, endptr, base);
}
uintmax_t strtoumax(const char *nptr, char **endptr, int base)
{
    return (uintmax_t)strtoull(nptr, endptr, base);
}
double strtod(const char *nptr, char **endptr)
{
    if (!nptr)
    {
        if (endptr)
            *endptr = NULL;
        return 0.0;
    }
    const char *s = nptr;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\v' || *s == '\f')
        s++;
    double sign = 1.0;
    if (*s == '-')
    {
        sign = -1.0;
        s++;
    }
    else if (*s == '+')
        s++;
    double val = 0.0;
    bool has_digits = false;
    while (*s >= '0' && *s <= '9')
    {
        val = val * 10.0 + (*s - '0');
        s++;
        has_digits = true;
    }
    if (*s == '.')
    {
        s++;
        double div = 10.0;
        while (*s >= '0' && *s <= '9')
        {
            val += (*s - '0') / div;
            div *= 10.0;
            s++;
            has_digits = true;
        }
    }
    if (!has_digits)
    {
        if (endptr)
            *endptr = (char *)nptr;
        return 0.0;
    }
    if (*s == 'e' || *s == 'E')
    {
        const char *exp_pos = s;
        s++;
        int exp_sign = 1;
        if (*s == '-')
        {
            exp_sign = -1;
            s++;
        }
        else if (*s == '+')
            s++;
        int exp_val = 0;
        bool has_exp_digits = false;
        while (*s >= '0' && *s <= '9')
        {
            if (exp_val < 10000)
                exp_val = exp_val * 10 + (*s - '0');
            s++;
            has_exp_digits = true;
        }
        if (!has_exp_digits)
            s = exp_pos;
        else
        {
            double scale = 1.0;
            double base = (exp_sign > 0) ? 10.0 : 0.1;
            while (exp_val > 0)
            {
                if (exp_val & 1)
                    scale *= base;
                exp_val >>= 1;
                if (exp_val > 0)
                    base *= base;
            }
            val *= scale;
        }
    }
    if (endptr)
        *endptr = (char *)s;
    return val * sign;
}
float strtof(const char *nptr, char **endptr)
{
    return (float)strtod(nptr, endptr);
}
long double strtold(const char *nptr, char **endptr)
{
    return (long double)strtod(nptr, endptr);
}

// end