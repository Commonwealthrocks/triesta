// exit.c
// last updated: 27/12/2026
#include "../stdio/stdio_internal.h"
#include "../tcb.h"
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <triesta_types.h>
#include <unistd.h>
#define INITIAL_ATEXIT_CAP 64
struct atexit_entry
{
    void (*fn_)(void *);
    void *arg_;
    void *dso_handle_;
    bool is_cxa_;
};
static struct atexit_entry atexit_static__[INITIAL_ATEXIT_CAP];
static struct atexit_entry *atexit_entries__ = atexit_static__;
static int atexit_cap__ = INITIAL_ATEXIT_CAP;
static int atexit_cnt__ = 0;
static volatile int atexit_lock__ = 0;
static volatile unsigned long atexit_owner__ = 0;
static int atexit_depth__ = 0;
static volatile int is_exiting__ = 0;
static void (**libc_fini_list__)(void) = 0;
static inline unsigned long exit_owner_id(void)
{
    return (unsigned long)(uintptr_t)__libc_cur_tcb();
}
static inline void lock_atexit(void)
{
    unsigned long me = exit_owner_id();
    if (__atomic_load_n(&atexit_lock__, __ATOMIC_ACQUIRE) != 0 &&
        __atomic_load_n(&atexit_owner__, __ATOMIC_RELAXED) == me)
    {
        atexit_depth__++;
        return;
    }
    while (__atomic_exchange_n(&atexit_lock__, 1, __ATOMIC_ACQUIRE) != 0)
        while (__atomic_load_n(&atexit_lock__, __ATOMIC_RELAXED) != 0)
            sched_yield();
    __atomic_store_n(&atexit_owner__, me, __ATOMIC_RELAXED);
    atexit_depth__ = 1;
}
static inline void unlock_atexit(void)
{
    if (atexit_depth__ > 1)
    {
        atexit_depth__--;
        return;
    }
    atexit_depth__ = 0;
    __atomic_store_n(&atexit_owner__, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&atexit_lock__, 0, __ATOMIC_RELEASE);
}
void __libc_set_fini_list(void (**fini_list)(void))
{
    libc_fini_list__ = fini_list;
}
static int reg_atexit_entry(void (*fn)(void *), void *arg, void *dso_handle, bool is_cxa)
{
    if (!fn)
        return -1;
    lock_atexit();
    if (atexit_cnt__ >= atexit_cap__)
    {
        int new_cap = atexit_cap__ * 2;
        if (new_cap <= atexit_cap__ || new_cap > 65536)
        {
            unlock_atexit();
            return -1;
        }
        struct atexit_entry *nb = 0;
        if (atexit_entries__ == atexit_static__)
        {
            nb = (struct atexit_entry *)malloc((size_t)new_cap * sizeof(struct atexit_entry));
            if (nb)
            {
                for (int i = 0; i < atexit_cnt__; i++)
                    nb[i] = atexit_static__[i];
            }
        }
        else
        {
            nb = (struct atexit_entry *)realloc(atexit_entries__, (size_t)new_cap * sizeof(struct atexit_entry));
        }
        if (!nb)
        {
            unlock_atexit();
            return -1;
        }
        atexit_entries__ = nb;
        atexit_cap__ = new_cap;
    }
    atexit_entries__[atexit_cnt__].fn_ = fn;
    atexit_entries__[atexit_cnt__].arg_ = arg;
    atexit_entries__[atexit_cnt__].dso_handle_ = dso_handle;
    atexit_entries__[atexit_cnt__].is_cxa_ = is_cxa;
    atexit_cnt__++;
    unlock_atexit();
    return 0;
}
int __cxa_atexit(void (*func)(void *), void *arg, void *dso_handle)
{
    return reg_atexit_entry(func, arg, dso_handle, true);
}
void __cxa_finalize(void *dso_handle)
{
    for (;;)
    {
        void (*fn)(void *) = 0;
        void *arg = 0;
        bool is_cxa = false;
        lock_atexit();
        for (int i = atexit_cnt__ - 1; i >= 0; i--)
        {
            if (!atexit_entries__[i].fn_)
                continue;
            if (dso_handle != 0 && atexit_entries__[i].dso_handle_ != dso_handle)
                continue;
            fn = atexit_entries__[i].fn_;
            arg = atexit_entries__[i].arg_;
            is_cxa = atexit_entries__[i].is_cxa_;
            atexit_entries__[i].fn_ = 0;
            break;
        }
        unlock_atexit();
        if (!fn)
            break;
        if (is_cxa)
            fn(arg);
        else
            ((void (*)(void))fn)();
    }
}
void __libc_cxa_finalize_range(uintptr_t start, uintptr_t end)
{
    if (start >= end)
        return;
    for (;;)
    {
        void (*fn)(void *) = 0;
        void *arg = 0;
        bool is_cxa = false;
        lock_atexit();
        for (int i = atexit_cnt__ - 1; i >= 0; i--)
        {
            if (!atexit_entries__[i].fn_)
                continue;
            uintptr_t fp = (uintptr_t)atexit_entries__[i].fn_;
            uintptr_t dh = (uintptr_t)atexit_entries__[i].dso_handle_;
            bool is_in_fn = (fp >= start && fp < end);
            bool is_in_dh = (dh >= start && dh < end);
            if (!is_in_fn && !is_in_dh)
                continue;
            fn = atexit_entries__[i].fn_;
            arg = atexit_entries__[i].arg_;
            is_cxa = atexit_entries__[i].is_cxa_;
            atexit_entries__[i].fn_ = 0;
            break;
        }
        unlock_atexit();
        if (!fn)
            break;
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
    if (__atomic_exchange_n(&is_exiting__, 1, __ATOMIC_ACQ_REL) != 0)
        _Exit(status);
    __cxa_finalize(0);
    if (libc_fini_list__)
        for (int i = 0; libc_fini_list__[i] != 0; i++)
            libc_fini_list__[i]();
    __stdio_flush_exit();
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