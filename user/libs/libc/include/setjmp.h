// setjmp.h
// last updated: 17/11/2026
#pragma once
typedef long long jmp_buf[8];
#ifdef __cplusplus
extern "C"
{
#endif
    int setjmp(jmp_buf env);
    void longjmp(jmp_buf env, int val) __attribute__((__noreturn__));
#ifdef __cplusplus
}
#endif

// end