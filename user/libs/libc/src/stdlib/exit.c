// exit.c
// last updated: 29/11/2026
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <triesta_types.h>
#include <unistd.h>
#define MAX_ATEXIT 64
struct atexit_entry
{
    void (*fn_)(void *);
    void *arg_;
    void *dso_handle_;
    bool is_cxa_;
};
static struct atexit_entry atexit_entries__[MAX_ATEXIT];
static int atexit_cnt__ = 0;
static void (**libc_fini_list__)(void) = 0;
void __libc_set_fini_list(void (**fini_list)(void))
{
    libc_fini_list__ = fini_list;
}
static int reg_atexit_entry(void (*fn)(void *), void *arg, void *dso_handle, bool is_cxa)
{
    if (!fn || atexit_cnt__ >= MAX_ATEXIT)
        return -1;
    atexit_entries__[atexit_cnt__].fn_ = fn;
    atexit_entries__[atexit_cnt__].arg_ = arg;
    atexit_entries__[atexit_cnt__].dso_handle_ = dso_handle;
    atexit_entries__[atexit_cnt__].is_cxa_ = is_cxa;
    atexit_cnt__++;
    return 0;
}
int __cxa_atexit(void (*func)(void *), void *arg, void *dso_handle)
{
    return reg_atexit_entry(func, arg, dso_handle, true);
}
void __cxa_finalize(void *dso_handle)
{
    for (int i = atexit_cnt__ - 1; i >= 0; i--)
    {
        if (!atexit_entries__[i].fn_)
            continue;
        if (dso_handle != 0 && atexit_entries__[i].dso_handle_ != dso_handle)
            continue;
        void (*fn)(void *) = atexit_entries__[i].fn_;
        void *arg = atexit_entries__[i].arg_;
        bool is_cxa = atexit_entries__[i].is_cxa_;
        atexit_entries__[i].fn_ = 0;
        if (is_cxa)
            fn(arg);
        else
            ((void (*)(void))fn)();
    }
}
int atexit(void (*function)(void))
{
    return reg_atexit_entry((void (*)(void *))function, 0, 0, false);
}
void exit(int status)
{
    __cxa_finalize(0);
    if (libc_fini_list__)
        for (int i = 0; libc_fini_list__[i] != 0; i++)
            libc_fini_list__[i]();
    fflush(0);
    syscall1(SYS_EXIT, status);
    while (1)
    {
    }
}
void _Exit(int status)
{
    syscall1(SYS_EXIT, (i64)status);
    while (1)
    {
    }
}
void abort(void)
{
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGABRT);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    raise(SIGABRT);
    signal(SIGABRT, SIG_DFL);
    raise(SIGABRT);
    _Exit(134);
}
void __assert_fail(const char *expr, const char *file, int line, const char *func)
{
    fprintf(stderr, "Assertion failed: %s, file %s, line %d (%s)\n", expr ? expr : "?", file ? file : "?", line, func ? func : "?");
    abort();
}
int system(const char *command)
{
    const char *sh = (access("/bin/sh", X_OK) == 0) ? "/bin/sh" : "/System/shell.elf";
    if (!command)
        return (access(sh, X_OK) == 0) ? 1 : 0;
    int pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0)
    {
        char *c_argv[] = {(char *)sh, "-c", (char *)command, NULL};
        execve(sh, c_argv, environ);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0)
    {
        if (errno != EINTR)
            return -1;
    }
    return status;
}

// end