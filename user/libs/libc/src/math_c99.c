// math_c99.c
// last updated: 29/11/2026
#include <math.h>
#include <triesta_types.h>
float expm1f(float x)
{
    return (float)expm1((double)x);
}
float log1pf(float x)
{
    return (float)log1p((double)x);
}
float remainderf(float x, float y)
{
    return (float)remainder((double)x, (double)y);
}
long double fabsl(long double x)
{
    return x < 0.0L ? -x : x;
}
long double floorl(long double x)
{
    return (long double)floor((double)x);
}
long double ceill(long double x)
{
    return (long double)ceil((double)x);
}
long double truncl(long double x)
{
    return (long double)trunc((double)x);
}
long double roundl(long double x)
{
    return (long double)round((double)x);
}
long double fmodl(long double x, long double y)
{
    return (long double)fmod((double)x, (double)y);
}
long double remainderl(long double x, long double y)
{
    return (long double)remainder((double)x, (double)y);
}
long double copysignl(long double x, long double y)
{
    return (long double)copysign((double)x, (double)y);
}
long double fminl(long double x, long double y)
{
    return (long double)fmin((double)x, (double)y);
}
long double fmaxl(long double x, long double y)
{
    return (long double)fmax((double)x, (double)y);
}
long double sqrtl(long double x)
{
    return (long double)sqrt((double)x);
}
long double cbrtl(long double x)
{
    return (long double)cbrt((double)x);
}
long double hypotl(long double x, long double y)
{
    return (long double)hypot((double)x, (double)y);
}
long double sinl(long double x)
{
    return (long double)sin((double)x);
}
long double cosl(long double x)
{
    return (long double)cos((double)x);
}
long double tanl(long double x)
{
    return (long double)tan((double)x);
}
long double asinl(long double x)
{
    return (long double)asin((double)x);
}
long double acosl(long double x)
{
    return (long double)acos((double)x);
}
long double atanl(long double x)
{
    return (long double)atan((double)x);
}
long double atan2l(long double y, long double x)
{
    return (long double)atan2((double)y, (double)x);
}
long double sinhl(long double x)
{
    return (long double)sinh((double)x);
}
long double coshl(long double x)
{
    return (long double)cosh((double)x);
}
long double tanhl(long double x)
{
    return (long double)tanh((double)x);
}
long double expl(long double x)
{
    return (long double)exp((double)x);
}
long double exp2l(long double x)
{
    return (long double)exp2((double)x);
}
long double expm1l(long double x)
{
    return (long double)expm1((double)x);
}
long double logl(long double x)
{
    return (long double)log((double)x);
}
long double log2l(long double x)
{
    return (long double)log2((double)x);
}
long double log10l(long double x)
{
    return (long double)log10((double)x);
}
long double log1pl(long double x)
{
    return (long double)log1p((double)x);
}
long double powl(long double x, long double y)
{
    return (long double)pow((double)x, (double)y);
}
long double ldexpl(long double x, int exp_val)
{
    return (long double)ldexp((double)x, exp_val);
}
long double frexpl(long double x, int *exp_out)
{
    return (long double)frexp((double)x, exp_out);
}
long double modfl(long double x, long double *iptr)
{
    double di = 0.0;
    double r = modf((double)x, &di);
    if (iptr)
        *iptr = (long double)di;
    return (long double)r;
}
double fma(double x, double y, double z)
{
    return x * y + z;
}
float fmaf(float x, float y, float z)
{
    return x * y + z;
}
long double fmal(long double x, long double y, long double z)
{
    return x * y + z;
}
double rint(double x)
{
    double t = trunc(x);
    double diff = x - t;
    if (diff > 0.5 || (diff == 0.5 && fmod(t, 2.0) != 0.0))
        return t + 1.0;
    if (diff < -0.5 || (diff == -0.5 && fmod(t, 2.0) != 0.0))
        return t - 1.0;
    return t;
}
float rintf(float x)
{
    return (float)rint((double)x);
}
long double rintl(long double x)
{
    return (long double)rint((double)x);
}
double nearbyint(double x)
{
    return rint(x);
}
float nearbyintf(float x)
{
    return rintf(x);
}
long double nearbyintl(long double x)
{
    return rintl(x);
}
long lrint(double x)
{
    return (long)rint(x);
}
long lrintf(float x)
{
    return (long)rintf(x);
}
long lrintl(long double x)
{
    return (long)rintl(x);
}
i64 llrint(double x)
{
    return (i64)rint(x);
}
i64 llrintf(float x)
{
    return (i64)rintf(x);
}
i64 llrintl(long double x)
{
    return (i64)rintl(x);
}
long lround(double x)
{
    return (long)round(x);
}
long lroundf(float x)
{
    return (long)roundf(x);
}
long lroundl(long double x)
{
    return (long)roundl(x);
}
i64 llround(double x)
{
    return (i64)round(x);
}
i64 llroundf(float x)
{
    return (i64)roundf(x);
}
i64 llroundl(long double x)
{
    return (i64)roundl(x);
}
double remquo(double x, double y, int *quo)
{
    double r = remainder(x, y);
    if (quo)
    {
        double q = (x - r) / y;
        int qi = (int)llround(q);
        *quo = qi & 7;
        if (q < 0)
            *quo = -(*quo);
    }
    return r;
}
float remquof(float x, float y, int *quo)
{
    return (float)remquo((double)x, (double)y, quo);
}
long double remquol(long double x, long double y, int *quo)
{
    return (long double)remquo((double)x, (double)y, quo);
}
double asinh(double x)
{
    return copysign(log(fabs(x) + sqrt(x * x + 1.0)), x);
}
float asinhf(float x)
{
    return (float)asinh((double)x);
}
long double asinhl(long double x)
{
    return (long double)asinh((double)x);
}
double acosh(double x)
{
    if (x < 1.0)
        return NAN;
    return log(x + sqrt((x - 1.0) * (x + 1.0)));
}
float acoshf(float x)
{
    return (float)acosh((double)x);
}
long double acoshl(long double x)
{
    return (long double)acosh((double)x);
}
double atanh(double x)
{
    if (fabs(x) > 1.0)
        return NAN;
    if (x == 1.0)
        return INFINITY;
    if (x == -1.0)
        return -INFINITY;
    return 0.5 * log((1.0 + x) / (1.0 - x));
}
float atanhf(float x)
{
    return (float)atanh((double)x);
}
long double atanhl(long double x)
{
    return (long double)atanh((double)x);
}
double erf(double x)
{
    // Abramowitz & Stegun 7.1.26 approximation (~1.5e-7 accuracy)
    double sign = (x < 0.0) ? -1.0 : 1.0;
    double ax = fabs(x);
    double t = 1.0 / (1.0 + 0.3275911 * ax);
    double y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t * exp(-ax * ax);
    return sign * y;
}
float erff(float x)
{
    return (float)erf((double)x);
}
long double erfl(long double x)
{
    return (long double)erf((double)x);
}
double erfc(double x)
{
    return 1.0 - erf(x);
}
float erfcf(float x)
{
    return (float)erfc((double)x);
}
long double erfcl(long double x)
{
    return (long double)erfc((double)x);
}
double lgamma(double x)
{
    // Stirling + recurrence for x > 0
    if (isnan(x))
        return x;
    if (x <= 0.0 && floor(x) == x)
        return INFINITY;
    double res = 0.0;
    double ax = x;
    bool is_neg = false;
    if (ax < 0.0)
    {
        is_neg = true;
        ax = 1.0 - ax;
    }
    while (ax < 7.0)
    {
        res -= log(ax);
        ax += 1.0;
    }
    res += (ax - 0.5) * log(ax) - ax + 0.5 * log(2.0 * M_PI) + 1.0 / (12.0 * ax) - 1.0 / (360.0 * ax * ax * ax);
    if (is_neg)
    {
        double s = sin(M_PI * x);
        return log(M_PI / fabs(s)) - res;
    }
    return res;
}
float lgammaf(float x)
{
    return (float)lgamma((double)x);
}
long double lgammal(long double x)
{
    return (long double)lgamma((double)x);
}
double tgamma(double x)
{
    if (isnan(x))
        return x;
    if (x == 0.0)
        return copysign(INFINITY, x);
    if (x < 0.0 && floor(x) == x)
        return NAN;
    double r = exp(lgamma(x));
    if (x < 0.0 && fmod(floor(x), 2.0) == 0.0)
        r = -r;
    return r;
}
float tgammaf(float x)
{
    return (float)tgamma((double)x);
}
long double tgammal(long double x)
{
    return (long double)tgamma((double)x);
}
double nan(const char *tagp)
{
    (void)tagp;
    return (double)NAN;
}
float nanf(const char *tagp)
{
    (void)tagp;
    return (float)NAN;
}
long double nanl(const char *tagp)
{
    (void)tagp;
    return (long double)NAN;
}
double scalbn(double x, int n)
{
    return ldexp(x, n);
}
float scalbnf(float x, int n)
{
    return ldexpf(x, n);
}
long double scalbnl(long double x, int n)
{
    return ldexpl(x, n);
}
double scalbln(double x, long n)
{
    return ldexp(x, (int)n);
}
float scalblnf(float x, long n)
{
    return ldexpf(x, (int)n);
}
long double scalblnl(long double x, long n)
{
    return ldexpl(x, (int)n);
}
int ilogb(double x)
{
    int e = 0;
    if (x == 0.0)
        return -0x7FFFFFFF;
    if (!isfinite(x))
        return 0x7FFFFFFF;
    frexp(x, &e);
    return e - 1;
}
int ilogbf(float x)
{
    return ilogb((double)x);
}
int ilogbl(long double x)
{
    return ilogb((double)x);
}
double logb(double x)
{
    if (isnan(x))
        return x;
    if (x == 0.0)
        return -(double)INFINITY;
    if (isinf(x))
        return (double)INFINITY;
    return (double)ilogb(x);
}
float logbf(float x)
{
    return (float)logb((double)x);
}
long double logbl(long double x)
{
    return (long double)logb((double)x);
}
double fdim(double x, double y)
{
    if (isnan(x) || isnan(y))
        return NAN;
    return (x > y) ? (x - y) : 0.0;
}
float fdimf(float x, float y)
{
    return (float)fdim((double)x, (double)y);
}
long double fdiml(long double x, long double y)
{
    return (long double)fdim((double)x, (double)y);
}
double nextafter(double x, double y)
{
    union
    {
        double d_;
        u64 u_;
    } ux;
    ux.d_ = x;
    if (isnan(x) || isnan(y))
        return x + y;
    if (x == y)
        return y;
    if (x == 0.0)
    {
        ux.u_ = (y < 0.0) ? 0x8000000000000001ULL : 1ULL;
        return ux.d_;
    }
    if ((x > 0.0) == (y > x))
        ux.u_++;
    else
        ux.u_--;
    return ux.d_;
}
float nextafterf(float x, float y)
{
    union
    {
        float f_;
        u32 u_;
    } ux;
    ux.f_ = x;
    if (isnan(x) || isnan(y))
        return x + y;
    if (x == y)
        return y;
    if (x == 0.0f)
    {
        ux.u_ = (y < 0.0f) ? 0x80000001U : 1U;
        return ux.f_;
    }
    if ((x > 0.0f) == (y > x))
        ux.u_++;
    else
        ux.u_--;
    return ux.f_;
}
long double nextafterl(long double x, long double y)
{
    return (long double)nextafter((double)x, (double)y);
}
double nexttoward(double x, long double y)
{
    return nextafter(x, (double)y);
}
float nexttowardf(float x, long double y)
{
    return nextafterf(x, (float)y);
}
long double nexttowardl(long double x, long double y)
{
    return nextafterl(x, y);
}

// end