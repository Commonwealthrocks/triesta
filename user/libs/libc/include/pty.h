// pty.h
// last updated: 16/12/2026
#pragma once
#include <sys/ioctl.h>
#include <sys/types.h>
#include <termios.h>
#ifdef __cplusplus
extern "C"
{
#endif
    int openpty(int *amaster, int *aslave, char *name, const struct termios *termp, const struct winsize *winp);
    pid_t forkpty(int *amaster, char *name, const struct termios *termp, const struct winsize *winp);
    int login_tty(int fd);
#ifdef __cplusplus
}
#endif

// end