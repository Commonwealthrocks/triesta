// math.c
// last updated: 29/11/2026
#include <errno.h>
#include <math.h>
#include <triesta_types.h>
typedef union dbl_bits
{
    double d_;
    u64 u_;
} dbl_bits;
typedef union flt_bits
{
    float f_;
    u32 u_;
} flt_bits;
static u64 dbl_to_u64(double d)
{
    dbl_bits b;
    b.d_ = d;
    return b.u_;
}
static double u64_to_dbl(u64 u)
{
    dbl_bits b;
    b.u_ = u;
    return b.d_;
}
int __isnan_d(double x)
{
    u64 u = dbl_to_u64(x);
    return ((u & 0x7FF0000000000000ULL) == 0x7FF0000000000000ULL) && ((u & 0x000FFFFFFFFFFFFFULL) != 0);
}
int __isinf_d(double x)
{
    u64 u = dbl_to_u64(x);
    return (u & 0x7FFFFFFFFFFFFFFFULL) == 0x7FF0000000000000ULL;
}
int __isfinite_d(double x)
{
    u64 u = dbl_to_u64(x);
    return (u & 0x7FF0000000000000ULL) != 0x7FF0000000000000ULL;
}
int __signbit_d(double x)
{
    return (int)(dbl_to_u64(x) >> 63);
}
int __fpclassify_d(double x)
{
    u64 u = dbl_to_u64(x);
    u64 exp_bits = (u >> 52) & 0x7FFU;
    u64 mant = u & 0x000FFFFFFFFFFFFFULL;
    if (exp_bits == 0)
        return mant ? FP_SUBNORMAL : FP_ZERO;
    if (exp_bits == 0x7FFU)
        return mant ? FP_NAN : FP_INFINITE;
    return FP_NORMAL;
}
double fabs(double x)
{
    return u64_to_dbl(dbl_to_u64(x) & 0x7FFFFFFFFFFFFFFFULL);
}
double copysign(double x, double y)
{
    u64 ux = dbl_to_u64(x) & 0x7FFFFFFFFFFFFFFFULL;
    u64 sy = dbl_to_u64(y) & 0x8000000000000000ULL;
    return u64_to_dbl(ux | sy);
}
double trunc(double x)
{
    if (!__isfinite_d(x))
        return x;
    u64 u = dbl_to_u64(x);
    int exp_val = (int)((u >> 52) & 0x7FFU) - 1023;
    if (exp_val < 0)
        return copysign(0.0, x);
    if (exp_val >= 52)
        return x;
    u64 frac_mask = (1ULL << (52 - exp_val)) - 1ULL;
    return u64_to_dbl(u & ~frac_mask);
}
double floor(double x)
{
    if (!__isfinite_d(x))
        return x;
    double t = trunc(x);
    if (x < 0.0 && t != x)
        return t - 1.0;
    return t;
}
double ceil(double x)
{
    if (!__isfinite_d(x))
        return x;
    double t = trunc(x);
    if (x > 0.0 && t != x)
        return t + 1.0;
    return t;
}
double round(double x)
{
    if (!__isfinite_d(x))
        return x;
    return (x >= 0.0) ? floor(x + 0.5) : ceil(x - 0.5);
}
double fmod(double x, double y)
{
    if (!__isfinite_d(x) || __isnan_d(y) || y == 0.0)
        return (double)NAN;
    if (__isinf_d(y) || x == 0.0)
        return x;
    double ax = fabs(x);
    double ay = fabs(y);
    if (ax < ay)
        return x;
    int ex = 0;
    int ey = 0;
    frexp(ax, &ex);
    frexp(ay, &ey);
    int diff = ex - ey;
    while (diff >= 0)
    {
        double scaled = ldexp(ay, diff);
        if (ax >= scaled)
            ax -= scaled;
        diff--;
    }
    return copysign(ax, x);
}
double remainder(double x, double y)
{
    if (!__isfinite_d(x) || __isnan_d(y) || y == 0.0)
        return (double)NAN;
    if (__isinf_d(y) || x == 0.0)
        return x;
    double ay = fabs(y);
    double r = fmod(fabs(x), ay);
    if (r + r > ay || (r + r == ay && fmod(fabs(x) - r, ay + ay) != 0.0))
        r -= ay;
    return __signbit_d(x) ? -r : r;
}
double fmin(double x, double y)
{
    if (__isnan_d(x))
        return y;
    if (__isnan_d(y))
        return x;
    return (x < y) ? x : y;
}
double fmax(double x, double y)
{
    if (__isnan_d(x))
        return y;
    if (__isnan_d(y))
        return x;
    return (x > y) ? x : y;
}
double sqrt(double x)
{
    if (x < 0.0)
    {
        errno = EDOM;
        return (double)NAN;
    }
    double res;
    __asm__ __volatile__("sqrtsd %1, %0" : "=x"(res) : "x"(x));
    return res;
}
double ldexp(double x, int exp_val)
{
    if (!__isfinite_d(x) || x == 0.0)
        return x;
    while (exp_val > 1023)
    {
        x *= u64_to_dbl((u64)(1023 + 1023) << 52);
        exp_val -= 1023;
        if (!__isfinite_d(x))
            return x;
    }
    while (exp_val < -1022)
    {
        x *= u64_to_dbl((u64)(-1022 + 1023) << 52);
        exp_val += 1022;
        if (x == 0.0)
            return x;
    }
    double scale = u64_to_dbl((u64)(exp_val + 1023) << 52);
    return x * scale;
}
double frexp(double x, int *exp_out)
{
    if (!__isfinite_d(x) || x == 0.0)
    {
        if (exp_out)
            *exp_out = 0;
        return x;
    }
    u64 u = dbl_to_u64(x);
    int e = (int)((u >> 52) & 0x7FFU);
    if (e == 0)
    {
        // normalize subnormal inputs before extracting exponent
        x *= ldexp(1.0, 54);
        u = dbl_to_u64(x);
        e = (int)((u >> 52) & 0x7FFU) - 54;
    }
    int exp_val = e - 1022;
    if (exp_out)
        *exp_out = exp_val;
    u = (u & 0x800FFFFFFFFFFFFFULL) | ((u64)1022 << 52);
    return u64_to_dbl(u);
}
double modf(double x, double *iptr)
{
    if (!__isfinite_d(x))
    {
        if (iptr)
            *iptr = x;
        return __isnan_d(x) ? x : copysign(0.0, x);
    }
    double i = trunc(x);
    if (iptr)
        *iptr = i;
    return x - i;
}
double cbrt(double x)
{
    if (!__isfinite_d(x) || x == 0.0)
        return x;
    bool is_neg = (x < 0.0);
    double ax = fabs(x);
    int e = 0;
    double m = frexp(ax, &e);
    int rem = e % 3;
    if (rem < 0)
        rem += 3;
    e -= rem;
    m = ldexp(m, rem);
    double y = ldexp(0.5 + 0.5 * m, e / 3);
    for (int i = 0; i < 6; i++)
        y = (2.0 * y + ax / (y * y)) / 3.0;
    return is_neg ? -y : y;
}
double hypot(double x, double y)
{
    if (__isinf_d(x) || __isinf_d(y))
        return (double)INFINITY;
    if (__isnan_d(x) || __isnan_d(y))
        return (double)NAN;
    x = fabs(x);
    y = fabs(y);
    if (x < y)
    {
        double t = x;
        x = y;
        y = t;
    }
    if (x == 0.0)
        return 0.0;
    double r = y / x;
    return x * sqrt(1.0 + r * r);
}
static void reduce_trig_pi2(double x, double *out_r, int *out_quad)
{
    const double inv_pi2 = 0.63661977236758134308;
    const double pi2_hi = 1.57079632679489655800e+00;
    const double pi2_lo = 6.12323399573676603587e-17;
    double k_d = round(x * inv_pi2);
    i64 k = (i64)k_d;
    double r = (x - k_d * pi2_hi) - k_d * pi2_lo;
    *out_r = r;
    *out_quad = (int)(k & 3);
}
static double sin_poly(double r)
{
    double r2 = r * r;
    // taylor minimax on [-pi/4, pi/4] up to r^15
    return r * (1.0 + r2 * (-1.0 / 6.0 + r2 * (1.0 / 120.0 + r2 * (-1.0 / 5040.0 + r2 * (1.0 / 362880.0 + r2 * (-1.0 / 39916800.0 + r2 * (1.0 / 6227020800.0 - r2 / 1307674368000.0)))))));
}
static double cos_poly(double r)
{
    double r2 = r * r;
    return 1.0 + r2 * (-0.5 + r2 * (1.0 / 24.0 + r2 * (-1.0 / 720.0 + r2 * (1.0 / 40320.0 + r2 * (-1.0 / 3628800.0 + r2 * (1.0 / 479001600.0 - r2 / 87178291200.0))))));
}
double sin(double x)
{
    if (!__isfinite_d(x))
        return (double)NAN;
    if (x == 0.0)
        return x;
    double r = 0.0;
    int q = 0;
    reduce_trig_pi2(x, &r, &q);
    switch (q & 3)
    {
    case 0:
        return sin_poly(r);
    case 1:
        return cos_poly(r);
    case 2:
        return -sin_poly(r);
    default:
        return -cos_poly(r);
    }
}
double cos(double x)
{
    if (!__isfinite_d(x))
        return (double)NAN;
    double r = 0.0;
    int q = 0;
    reduce_trig_pi2(x, &r, &q);
    switch (q & 3)
    {
    case 0:
        return cos_poly(r);
    case 1:
        return -sin_poly(r);
    case 2:
        return -cos_poly(r);
    default:
        return sin_poly(r);
    }
}
double tan(double x)
{
    if (!__isfinite_d(x))
        return (double)NAN;
    return sin(x) / cos(x);
}
double atan(double x)
{
    if (__isnan_d(x))
        return x;
    if (__isinf_d(x))
        return (x > 0.0) ? M_PI_2 : -M_PI_2;
    bool is_neg = false;
    if (x < 0.0)
    {
        is_neg = true;
        x = -x;
    }
    bool is_recip = false;
    if (x > 1.0)
    {
        is_recip = true;
        x = 1.0 / x;
    }
    const double tan_pi12 = 0.26794919243112270647;
    const double tan_pi6 = 0.57735026918962576451;
    bool is_shifted = false;
    if (x > tan_pi12)
    {
        is_shifted = true;
        x = (x - tan_pi6) / (1.0 + x * tan_pi6);
    }
    // | x | <= tan(pi / 12) converges quickly in 11 odd terms
    double x2 = x * x;
    double sum = x;
    double term = x;
    for (int n = 1; n <= 11; n++)
    {
        term *= -x2;
        sum += term / (double)(2 * n + 1);
    }
    if (is_shifted)
        sum += M_PI / 6.0;
    if (is_recip)
        sum = M_PI_2 - sum;
    return is_neg ? -sum : sum;
}
double atan2(double y, double x)
{
    if (__isnan_d(y) || __isnan_d(x))
        return (double)NAN;
    if (x > 0.0)
        return atan(y / x);
    if (x < 0.0)
        return (y >= 0.0) ? (atan(y / x) + M_PI) : (atan(y / x) - M_PI);
    if (y > 0.0)
        return M_PI_2;
    if (y < 0.0)
        return -M_PI_2;
    return 0.0;
}
double asin(double x)
{
    if (__isnan_d(x))
        return x;
    if (fabs(x) > 1.0)
    {
        errno = EDOM;
        return (double)NAN;
    }
    if (fabs(x) == 1.0)
        return (x > 0.0) ? M_PI_2 : -M_PI_2;
    return atan2(x, sqrt(1.0 - x * x));
}
double acos(double x)
{
    if (__isnan_d(x))
        return x;
    if (fabs(x) > 1.0)
    {
        errno = EDOM;
        return (double)NAN;
    }
    return M_PI_2 - asin(x);
}
double exp(double x)
{
    if (__isnan_d(x))
        return x;
    if (x > 709.782712893384)
    {
        errno = ERANGE;
        return (double)INFINITY;
    }
    if (x < -745.1332191019412)
        return 0.0;
    const double ln2_hi = 6.93147180369123816490e-01;
    const double ln2_lo = 1.90821492927058770002e-10;
    double k_d = round(x * M_LOG2E);
    int k = (int)k_d;
    double r = (x - k_d * ln2_hi) - k_d * ln2_lo;
    double sum = 1.0;
    double term = 1.0;
    for (int n = 1; n <= 16; n++)
    {
        term *= r / (double)n;
        sum += term;
    }
    return ldexp(sum, k);
}
double exp2(double x)
{
    return exp(x * M_LN2);
}
double expm1(double x)
{
    if (fabs(x) < 1e-4)
        return x * (1.0 + x * (0.5 + x * (1.0 / 6.0 + x / 24.0)));
    return exp(x) - 1.0;
}
double log(double x)
{
    if (__isnan_d(x))
        return x;
    if (x < 0.0)
    {
        errno = EDOM;
        return (double)NAN;
    }
    if (x == 0.0)
    {
        errno = ERANGE;
        return -(double)INFINITY;
    }
    if (__isinf_d(x))
        return x;
    int e = 0;
    double m = frexp(x, &e);
    if (m < M_SQRT1_2)
    {
        m *= 2.0;
        e -= 1;
    }
    double u = (m - 1.0) / (m + 1.0);
    double u2 = u * u;
    double poly = 1.0;
    double pow_u2 = u2;
    for (int k = 1; k <= 10; k++)
    {
        poly += pow_u2 / (double)(2 * k + 1);
        pow_u2 *= u2;
    }
    return 2.0 * u * poly + (double)e * M_LN2;
}
double log2(double x)
{
    return log(x) * M_LOG2E;
}
double log10(double x)
{
    return log(x) * M_LOG10E;
}
double log1p(double x)
{
    if (fabs(x) < 1e-4)
        return x * (1.0 - x * (0.5 - x * (1.0 / 3.0 - x * 0.25)));
    return log(1.0 + x);
}
double pow(double x, double y)
{
    if (y == 0.0 || x == 1.0)
        return 1.0;
    if (__isnan_d(x) || __isnan_d(y))
        return (double)NAN;
    if (__isinf_d(y))
    {
        double ax = fabs(x);
        if (ax == 1.0)
            return 1.0;
        if (y > 0.0)
            return (ax > 1.0) ? (double)INFINITY : 0.0;
        return (ax < 1.0) ? (double)INFINITY : 0.0;
    }
    bool y_is_int = (y == floor(y));
    bool y_is_odd_int = (y_is_int && fabs(y) < 9007199254740992.0 && fmod(fabs(y), 2.0) == 1.0);
    if (x == 0.0)
    {
        if (y > 0.0)
            return y_is_odd_int ? x : 0.0;
        return y_is_odd_int ? copysign((double)INFINITY, x) : (double)INFINITY;
    }
    if (__isinf_d(x))
    {
        if (x > 0.0)
            return (y > 0.0) ? (double)INFINITY : 0.0;
        if (y > 0.0)
            return y_is_odd_int ? -(double)INFINITY : (double)INFINITY;
        return y_is_odd_int ? -0.0 : 0.0;
    }
    if (y_is_int && fabs(y) <= 4294967295.0)
    {
        i64 n = (i64)y;
        bool is_inv = false;
        if (n < 0)
        {
            is_inv = true;
            n = -n;
        }
        double base = x;
        double res = 1.0;
        while (n > 0)
        {
            if (n & 1LL)
                res *= base;
            n >>= 1;
            if (n > 0)
                base *= base;
        }
        return is_inv ? (1.0 / res) : res;
    }
    if (x < 0.0)
    {
        if (y_is_int)
        {
            double mag = exp(y * log(-x));
            return y_is_odd_int ? -mag : mag;
        }
        errno = EDOM;
        return (double)NAN;
    }
    return exp(y * log(x));
}
double sinh(double x)
{
    if (!__isfinite_d(x))
        return x;
    if (fabs(x) < 1e-4)
        return x * (1.0 + x * x / 6.0);
    return 0.5 * (exp(x) - exp(-x));
}
double cosh(double x)
{
    if (!__isfinite_d(x))
        return fabs(x);
    return 0.5 * (exp(x) + exp(-x));
}
double tanh(double x)
{
    if (__isnan_d(x))
        return x;
    if (x > 20.0)
        return 1.0;
    if (x < -20.0)
        return -1.0;
    double e2x = exp(2.0 * x);
    return (e2x - 1.0) / (e2x + 1.0);
}
float sqrtf(float x)
{
    float res;
    __asm__ __volatile__("sqrtss %1, %0" : "=x"(res) : "x"(x));
    return res;
}
float fabsf(float x)
{
    flt_bits b;
    b.f_ = x;
    b.u_ &= 0x7FFFFFFFU;
    return b.f_;
}
float floorf(float x)
{
    return (float)floor((double)x);
}
float ceilf(float x)
{
    return (float)ceil((double)x);
}
float truncf(float x)
{
    return (float)trunc((double)x);
}
float roundf(float x)
{
    return (float)round((double)x);
}
float fmodf(float x, float y)
{
    return (float)fmod((double)x, (double)y);
}
float copysignf(float x, float y)
{
    return (float)copysign((double)x, (double)y);
}
float fminf(float x, float y)
{
    return (float)fmin((double)x, (double)y);
}
float fmaxf(float x, float y)
{
    return (float)fmax((double)x, (double)y);
}
float cbrtf(float x)
{
    return (float)cbrt((double)x);
}
float hypotf(float x, float y)
{
    return (float)hypot((double)x, (double)y);
}
float sinf(float x)
{
    return (float)sin((double)x);
}
float cosf(float x)
{
    return (float)cos((double)x);
}
float tanf(float x)
{
    return (float)tan((double)x);
}
float asinf(float x)
{
    return (float)asin((double)x);
}
float acosf(float x)
{
    return (float)acos((double)x);
}
float atanf(float x)
{
    return (float)atan((double)x);
}
float atan2f(float y, float x)
{
    return (float)atan2((double)y, (double)x);
}
float sinhf(float x)
{
    return (float)sinh((double)x);
}
float coshf(float x)
{
    return (float)cosh((double)x);
}
float tanhf(float x)
{
    return (float)tanh((double)x);
}
float expf(float x)
{
    return (float)exp((double)x);
}
float exp2f(float x)
{
    return (float)exp2((double)x);
}
float logf(float x)
{
    return (float)log((double)x);
}
float log2f(float x)
{
    return (float)log2((double)x);
}
float log10f(float x)
{
    return (float)log10((double)x);
}
float powf(float x, float y)
{
    return (float)pow((double)x, (double)y);
}
float ldexpf(float x, int exp_val)
{
    return (float)ldexp((double)x, exp_val);
}
float frexpf(float x, int *exp_out)
{
    return (float)frexp((double)x, exp_out);
}
float modff(float x, float *iptr)
{
    double di = 0.0;
    double r = modf((double)x, &di);
    if (iptr)
        *iptr = (float)di;
    return (float)r;
}
int ifloorf(float x)
{
    return (int)floorf(x);
}
int iceilf(float x)
{
    return (int)ceilf(x);
}

// end