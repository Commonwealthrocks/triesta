// math.c
// last updated: 17/11/2026
#include "dlib/math.h"
#ifdef __SSE__
float sqrtf(float x)
{
    float res;
    __asm__ __volatile__("sqrtss %1, %0" : "=x"(res) : "x"(x));
    return res;
}
float fabsf(float x)
{
    return x < 0.0f ? -x : x;
}
float floorf(float x)
{
    int i = (int)x;
    if (x < 0.0f && x != (float)i)
        return (float)(i - 1);
    return (float)i;
}
float ceilf(float x)
{
    int i = (int)x;
    if (x > 0.0f && x != (float)i)
        return (float)(i + 1);
    return (float)i;
}
int ifloorf(float x)
{
    return (int)floorf(x);
}
int iceilf(float x)
{
    return (int)ceilf(x);
}
float fmodf(float x, float y)
{
    (void)x;
    (void)y;
    return 0.0f;
}
float cosf(float x)
{
    (void)x;
    return 0.0f;
}
float acosf(float x)
{
    (void)x;
    return 0.0f;
}
float powf(float x, float y)
{
    (void)x;
    (void)y;
    return 0.0f;
}
#else
typedef int krnl_math_no_sse_stub_t;
#endif

// end