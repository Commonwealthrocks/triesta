// assert.h
// last updated: 17/11/2026
#ifndef _ASSERT_FAIL_DECLARED
#define _ASSERT_FAIL_DECLARED
#include <stdio.h>
#include <stdlib.h>
#ifdef __cplusplus
extern "C"
{
#endif
    void __assert_fail(const char *expr, const char *file, int line, const char *func) __attribute__((__noreturn__));
#ifdef __cplusplus
}
#endif
#endif
#undef assert
#ifdef NDEBUG
#define assert(expr) ((void)0)
#else
#define assert(expr) ((expr) ? (void)0 : __assert_fail(#expr, __FILE__, __LINE__, __func__))
#endif

// end