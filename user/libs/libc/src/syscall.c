// syscall.c
// last updated: 20/11/2026
#include <sys/syscall.h>
#include <triesta_types.h>
#include "tcb.h"
#undef errno
int errno = 0;
int *__errno_location(void)
{
    return &__libc_cur_tcb()->errno_val_;
}
i64 __syscall_ret(i64 ret)
{
    if (ret < 0)
    {
        *__errno_location() = (int)(-ret);
        return -1;
    }
    return ret;
}
i64 __syscall_keep_ret(i64 ret)
{
    if (ret < 0)
        *__errno_location() = (int)(-ret);
    return ret;
}
i64 syscall0(i64 num)
{
    i64 ret;
    register i64 z1 __asm__("rdi") = 0;
    register i64 z2 __asm__("rsi") = 0;
    register i64 z3 __asm__("rdx") = 0;
    __asm__ __volatile__("syscall" : "=a"(ret) : "a"(num), "r"(z1), "r"(z2), "r"(z3) : "rcx", "r11", "memory");
    return ret;
}
i64 syscall1(i64 num, i64 arg1)
{
    i64 ret;
    register i64 r_arg1 __asm__("rdi") = arg1;
    register i64 z2 __asm__("rsi") = 0;
    register i64 z3 __asm__("rdx") = 0;
    __asm__ __volatile__("syscall" : "=a"(ret) : "a"(num), "r"(r_arg1), "r"(z2), "r"(z3) : "rcx", "r11", "memory");
    return ret;
}
i64 syscall2(i64 num, i64 arg1, i64 arg2)
{
    i64 ret;
    register i64 r_arg1 __asm__("rdi") = arg1;
    register i64 r_arg2 __asm__("rsi") = arg2;
    register i64 z3 __asm__("rdx") = 0;
    __asm__ __volatile__("syscall" : "=a"(ret) : "a"(num), "r"(r_arg1), "r"(r_arg2), "r"(z3) : "rcx", "r11", "memory");
    return ret;
}
i64 syscall3(i64 num, i64 arg1, i64 arg2, i64 arg3)
{
    i64 ret;
    register i64 r_arg1 __asm__("rdi") = arg1;
    register i64 r_arg2 __asm__("rsi") = arg2;
    register i64 r_arg3 __asm__("rdx") = arg3;
    __asm__ __volatile__("syscall" : "=a"(ret) : "a"(num), "r"(r_arg1), "r"(r_arg2), "r"(r_arg3) : "rcx", "r11", "memory");
    return ret;
}
i64 syscall4(i64 num, i64 arg1, i64 arg2, i64 arg3, i64 arg4)
{
    i64 ret;
    register i64 r_arg1 __asm__("rdi") = arg1;
    register i64 r_arg2 __asm__("rsi") = arg2;
    register i64 r_arg3 __asm__("rdx") = arg3;
    register i64 r_arg4 __asm__("r10") = arg4;
    __asm__ __volatile__("syscall" : "=a"(ret) : "a"(num), "r"(r_arg1), "r"(r_arg2), "r"(r_arg3), "r"(r_arg4) : "rcx", "r11", "memory");
    return ret;
}

// end