// signal.c
// last updated: 20/12/2026
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
extern i64 __syscall_ret(i64 ret);
void __libc_sigreturn(void);
__asm__( ".pushsection .text,\"ax\",@progbits\n" ".global __libc_sigreturn\n" ".type __libc_sigreturn, @function\n" "__libc_sigreturn:\n" "    mov $87, %rax\n" "    syscall\n" ".popsection\n" );
sighandler_t signal(int signum, sighandler_t handler)
{
    i64 res = syscall3(SYS_SIGNAL, (i64)signum, (i64)handler, (i64)__libc_sigreturn);
    if (res < 0 && res > -4096)
    {
        errno = (int)-res;
        return SIG_ERR;
    }
    return (sighandler_t)res;
}
int raise(int sig)
{
    return (int)__syscall_ret(syscall3(SYS_TGKILL, (i64)getpid(), (i64)syscall0(SYS_GETTID), (i64)sig));
}
int sigemptyset(sigset_t *set)
{
    if (!set)
    {
        errno = EINVAL;
        return -1;
    }
    *set = 0;
    return 0;
}
int sigfillset(sigset_t *set)
{
    if (!set)
    {
        errno = EINVAL;
        return -1;
    }
    *set = ~0U;
    return 0;
}
int sigaddset(sigset_t *set, int signum)
{
    if (!set || signum <= 0 || signum >= NSIG)
    {
        errno = EINVAL;
        return -1;
    }
    *set |= (1U << signum);
    return 0;
}
int sigdelset(sigset_t *set, int signum)
{
    if (!set || signum <= 0 || signum >= NSIG)
    {
        errno = EINVAL;
        return -1;
    }
    *set &= ~(1U << signum);
    return 0;
}
int sigismember(const sigset_t *set, int signum)
{
    if (!set || signum <= 0 || signum >= NSIG)
    {
        errno = EINVAL;
        return -1;
    }
    return (*set & (1U << signum)) ? 1 : 0;
}
int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact)
{
    struct sigaction kact;
    const struct sigaction *act_ptr = act;
    if (act)
    {
        kact = *act;
        if (kact.sa_handler != SIG_DFL && kact.sa_handler != SIG_IGN)
        {
            if (!(kact.sa_flags & SA_RESTORER) || !kact.sa_restorer)
            {
                kact.sa_restorer = __libc_sigreturn;
                kact.sa_flags |= SA_RESTORER;
            }
        }
        else
            kact.sa_restorer = 0;
        act_ptr = &kact;
    }
    return (int)__syscall_ret(syscall3(SYS_SIGACTION, (i64)signum, (i64)act_ptr, (i64)oldact));
}
int sigprocmask(int how, const sigset_t *set, sigset_t *oldset)
{
    return (int)__syscall_ret(syscall3(SYS_SIGPROCMASK, (i64)how, (i64)set, (i64)oldset));
}
int sigpending(sigset_t *set)
{
    if (!set)
    {
        errno = EINVAL;
        return -1;
    }
    return (int)__syscall_ret(syscall1(SYS_SIGPENDING, (i64)set));
}
int sigsuspend(const sigset_t *mask)
{
    if (!mask)
    {
        errno = EINVAL;
        return -1;
    }
    sigset_t old;
    if (sigprocmask(SIG_SETMASK, mask, &old) < 0)
        return -1;
    poll(0, 0, -1);
    sigprocmask(SIG_SETMASK, &old, 0);
    errno = EINTR;
    return -1;
}
int pthread_sigmask(int how, const sigset_t *set, sigset_t *oldset)
{
    int saved_errno = errno;
    i64 rc = syscall3(SYS_SIGPROCMASK, (i64)how, (i64)set, (i64)oldset);
    errno = saved_errno;
    return (rc < 0) ? (int)(-rc) : 0;
}
char *strsignal(int sig)
{
    switch (sig)
    {
        case SIGHUP:
            return (char *)"Hangup";
        case SIGINT:
            return (char *)"Interrupt";
        case SIGQUIT:
            return (char *)"Quit";
        case SIGILL:
            return (char *)"Illegal instruction";
        case SIGTRAP:
            return (char *)"Trace/breakpoint trap";
        case SIGABRT:
            return (char *)"Aborted";
        case SIGBUS:
            return (char *)"Bus error";
        case SIGFPE:
            return (char *)"Floating point exception";
        case SIGKILL:
            return (char *)"Killed";
        case SIGUSR1:
            return (char *)"User defined signal 1";
        case SIGSEGV:
            return (char *)"Segmentation fault";
        case SIGUSR2:
            return (char *)"User defined signal 2";
        case SIGPIPE:
            return (char *)"Broken pipe";
        case SIGALRM:
            return (char *)"Alarm clock";
        case SIGTERM:
            return (char *)"Terminated";
        case SIGCHLD:
            return (char *)"Child exited";
        case SIGCONT:
            return (char *)"Continued";
        case SIGSTOP:
            return (char *)"Stopped (signal)";
        case SIGTSTP:
            return (char *)"Stopped";
        case SIGWINCH:
            return (char *)"Window changed";
        default:
            return (char *)"Unknown signal";
    }
}

// end