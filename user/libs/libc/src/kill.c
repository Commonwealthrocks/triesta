// kill.c
// last updated: 16/12/2026
#include "errno.h"
#include "signal.h"
#include "sys/syscall.h"
#include "unistd.h"
#include <triesta_types.h>
extern i64 __syscall_ret(i64 ret);
int kill(int pid, int sig)
{
    return (int)__syscall_ret(syscall2(SYS_KILL, (i64)pid, (i64)sig));
}
int killpg(int pgrp, int sig)
{
    if (pgrp < 0)
    {
        errno = EINVAL;
        return -1;
    }
    return kill(-pgrp, sig);
}

// end