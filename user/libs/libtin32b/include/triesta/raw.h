// raw.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define SYS_TIN_HANDLE_CLOSE 160
#define SYS_TIN_HANDLE_DUP 161
#define SYS_TIN_HANDLE_INFO 162
#define SYS_TIN_EVENT_CREATE 163
#define SYS_TIN_EVENT_SIGNAL 164
    static inline i64 tin_raw_call3(i64 num, i64 arg1, i64 arg2, i64 arg3)
    {
        i64 ret;
        register i64 r1 __asm__("rdi") = arg1;
        register i64 r2 __asm__("rsi") = arg2;
        register i64 r3 __asm__("rdx") = arg3;
        __asm__ __volatile__("syscall" : "=a"(ret) : "a"(num), "r"(r1), "r"(r2), "r"(r3) : "rcx", "r11", "memory");
        return ret;
    }
    static inline i64 tin_raw_call2(i64 num, i64 arg1, i64 arg2)
    {
        return tin_raw_call3(num, arg1, arg2, 0);
    }
    static inline i64 tin_raw_call1(i64 num, i64 arg1)
    {
        return tin_raw_call3(num, arg1, 0, 0);
    }
#ifdef __cplusplus
}
#endif

// end