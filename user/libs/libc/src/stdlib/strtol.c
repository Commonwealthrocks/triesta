// strtol.c
// last updated: 29/11/2026
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <triesta_types.h>
static int digit_val(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z')
        return c - 'A' + 10;
    return -1;
}
static bool is_ci_prefix(const char *s, const char *lit)
{
    while (*lit)
    {
        char a = *s++;
        char b = *lit++;
        if (a >= 'A' && a <= 'Z')
            a = (char)(a - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}
static u64 strto_u64_ex(const char *nptr, char **out_endptr, int base, bool *out_is_neg, bool *out_overflow)
{
    *out_is_neg = false;
    *out_overflow = false;
    if (!nptr || (base != 0 && (base < 2 || base > 36)))
    {
        if (base != 0 && (base < 2 || base > 36))
            errno = EINVAL;
        if (out_endptr)
            *out_endptr = (char *)nptr;
        return 0;
    }
    const char *s = nptr;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\v' || *s == '\f')
        s++;
    bool is_neg = false;
    if (*s == '-')
    {
        is_neg = true;
        s++;
    }
    else if (*s == '+')
        s++;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
    {
        int d2 = digit_val(s[2]);
        if (d2 >= 0 && d2 < 16)
        {
            s += 2;
            base = 16;
        }
        else if (base == 0)
            base = 8;
    }
    else if (base == 0)
        base = (s[0] == '0') ? 8 : 10;
    u64 val = 0;
    bool overflow = false;
    const char *digits_start = s;
    u64 ub = (u64)base;
    u64 cutoff = ULLONG_MAX / ub;
    u64 cutlim = ULLONG_MAX % ub;
    while (*s)
    {
        int d = digit_val(*s);
        if (d < 0 || d >= base)
            break;
        if (!overflow)
        {
            if (val > cutoff || (val == cutoff && (u64)d > cutlim))
                overflow = true;
            else
                val = val * ub + (u64)d;
        }
        s++;
    }
    if (out_endptr)
        *out_endptr = (char *)((s == digits_start) ? nptr : s);
    *out_is_neg = is_neg;
    *out_overflow = overflow;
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
    return (unsigned long)strtoull(nptr, endptr, base);
}
long long strtoll(const char *nptr, char **endptr, int base)
{
    bool is_neg = false;
    bool overflow = false;
    u64 v = strto_u64_ex(nptr, endptr, base, &is_neg, &overflow);
    if (is_neg)
    {
        u64 neg_max = (u64)LLONG_MAX + 1ULL;
        if (overflow || v > neg_max)
        {
            errno = ERANGE;
            return LLONG_MIN;
        }
        if (v == neg_max)
            return LLONG_MIN;
        return -(long long)v;
    }
    if (overflow || v > (u64)LLONG_MAX)
    {
        errno = ERANGE;
        return LLONG_MAX;
    }
    return (long long)v;
}
unsigned long long strtoull(const char *nptr, char **endptr, int base)
{
    bool is_neg = false;
    bool overflow = false;
    u64 v = strto_u64_ex(nptr, endptr, base, &is_neg, &overflow);
    if (overflow)
    {
        errno = ERANGE;
        return ULLONG_MAX;
    }
    return is_neg ? (unsigned long long)(0ULL - v) : (unsigned long long)v;
}
intmax_t strtoimax(const char *nptr, char **endptr, int base)
{
    return (intmax_t)strtoll(nptr, endptr, base);
}
uintmax_t strtoumax(const char *nptr, char **endptr, int base)
{
    return (uintmax_t)strtoull(nptr, endptr, base);
}
static bool strtod_is_finite(double x)
{
    union
    {
        double d_;
        u64 u_;
    } u;
    u.d_ = x;
    return ((u.u_ >> 52) & 0x7FFULL) != 0x7FFULL;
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
    if (is_ci_prefix(s, "infinity"))
    {
        if (endptr)
            *endptr = (char *)(s + 8);
        return sign * (double)INFINITY;
    }
    if (is_ci_prefix(s, "inf"))
    {
        if (endptr)
            *endptr = (char *)(s + 3);
        return sign * (double)INFINITY;
    }
    if (is_ci_prefix(s, "nan"))
    {
        s += 3;
        if (*s == '(')
        {
            const char *p = s + 1;
            while ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') ||
                   (*p >= 'A' && *p <= 'Z') || *p == '_')
                p++;
            if (*p == ')')
                s = p + 1;
        }
        if (endptr)
            *endptr = (char *)s;
        return copysign((double)NAN, sign);
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
    {
        const char *h = s + 2;
        double hval = 0.0;
        bool has_hex = false;
        int d;
        while ((d = digit_val(*h)) >= 0 && d < 16)
        {
            hval = hval * 16.0 + (double)d;
            h++;
            has_hex = true;
        }
        if (*h == '.')
        {
            h++;
            double frac = 1.0 / 16.0;
            while ((d = digit_val(*h)) >= 0 && d < 16)
            {
                hval += (double)d * frac;
                frac /= 16.0;
                h++;
                has_hex = true;
            }
        }
        if (has_hex)
        {
            s = h;
            int pexp = 0;
            if (*s == 'p' || *s == 'P')
            {
                const char *epos = s;
                s++;
                int esign = 1;
                if (*s == '-')
                {
                    esign = -1;
                    s++;
                }
                else if (*s == '+')
                    s++;
                bool has_ed = false;
                while (*s >= '0' && *s <= '9')
                {
                    if (pexp < 100000)
                        pexp = pexp * 10 + (*s - '0');
                    s++;
                    has_ed = true;
                }
                if (!has_ed)
                    s = epos;
                else
                    pexp *= esign;
            }
            if (hval != 0.0 && pexp != 0)
            {
                double scaled = ldexp(hval, pexp);
                if (!strtod_is_finite(scaled) || scaled == 0.0)
                    errno = ERANGE;
                hval = scaled;
            }
            if (endptr)
                *endptr = (char *)s;
            return copysign(hval, sign);
        }
    }
    double val = 0.0;
    bool has_digits = false;
    bool has_nonzero = false;
    int extra_exp = 0;
    int sig_digits = 0;
    while (*s >= '0' && *s <= '9')
    {
        int d = *s - '0';
        if (d != 0)
            has_nonzero = true;
        if (has_nonzero)
        {
            if (sig_digits < 20)
            {
                val = val * 10.0 + (double)d;
                sig_digits++;
            }
            else
            {
                extra_exp++;
            }
        }
        s++;
        has_digits = true;
    }
    if (*s == '.')
    {
        s++;
        while (*s >= '0' && *s <= '9')
        {
            int d = *s - '0';
            if (d != 0)
                has_nonzero = true;
            if (has_nonzero)
            {
                if (sig_digits < 20)
                {
                    val = val * 10.0 + (double)d;
                    sig_digits++;
                    extra_exp--;
                }
            }
            else
            {
                extra_exp--;
            }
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
    int exp_val = 0;
    int exp_sign = 1;
    if (*s == 'e' || *s == 'E')
    {
        const char *exp_pos = s;
        s++;
        if (*s == '-')
        {
            exp_sign = -1;
            s++;
        }
        else if (*s == '+')
            s++;
        bool has_exp_digits = false;
        while (*s >= '0' && *s <= '9')
        {
            if (exp_val < 100000)
                exp_val = exp_val * 10 + (*s - '0');
            s++;
            has_exp_digits = true;
        }
        if (!has_exp_digits)
        {
            s = exp_pos;
            exp_val = 0;
        }
    }
    int total_exp = (exp_sign * exp_val) + extra_exp;
    if (has_nonzero && val != 0.0 && total_exp != 0)
    {
        if (total_exp > 310)
        {
            errno = ERANGE;
            val = (double)INFINITY;
        }
        else if (total_exp < -350)
        {
            errno = ERANGE;
            val = 0.0;
        }
        else
        {
            int e = total_exp;
            while (e > 0)
            {
                int step = (e > 22) ? 22 : e;
                double p10 = 1.0;
                for (int k = 0; k < step; k++)
                    p10 *= 10.0;
                val *= p10;
                e -= step;
            }
            while (e < 0)
            {
                int step = (-e > 22) ? 22 : -e;
                double p10 = 1.0;
                for (int k = 0; k < step; k++)
                    p10 *= 10.0;
                val /= p10;
                e += step;
            }
            if (!strtod_is_finite(val) || val == 0.0)
                errno = ERANGE;
        }
    }
    if (endptr)
        *endptr = (char *)s;
    return copysign(val, sign);
}
float strtof(const char *nptr, char **endptr)
{
    double d = strtod(nptr, endptr);
    float f = (float)d;
    if (strtod_is_finite(d) && d != 0.0 && (!strtod_is_finite((double)f) || f == 0.0f))
        errno = ERANGE;
    return f;
}
long double strtold(const char *nptr, char **endptr)
{
    return (long double)strtod(nptr, endptr);
}

// end