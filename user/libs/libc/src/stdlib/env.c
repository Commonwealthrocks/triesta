// env.c
// last updated: 09/12/2026
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
static char *empty_env__[1] = {0};
static char **env_list__ = 0;
static int env_cnt__ = 0;
static int env_cap__ = 0;
static bool is_env_init__ = false;
static volatile int env_lock__ = 0;
char **environ = empty_env__;
char *__progname = (char *)"triesta";
static const char *progname__ = 0;
static inline void lock_env(void)
{
    while (__atomic_exchange_n(&env_lock__, 1, __ATOMIC_ACQUIRE) != 0)
        while (__atomic_load_n(&env_lock__, __ATOMIC_RELAXED) != 0)
            sched_yield();
}
static inline void unlock_env(void)
{
    __atomic_store_n(&env_lock__, 0, __ATOMIC_RELEASE);
}
void __libc_env_atfork_prepare(void)
{
    lock_env();
}
void __libc_env_atfork_parent(void)
{
    unlock_env();
}
void __libc_env_atfork_child(void)
{
    __atomic_store_n(&env_lock__, 0, __ATOMIC_RELAXED);
}
static bool env_ensure_cap(int need)
{
    if (need < env_cap__)
        return true;
    int new_cap = env_cap__ ? (env_cap__ * 2) : 64;
    while (new_cap <= need)
        new_cap *= 2;
    char **nl = (char **)realloc(env_list__, (usize)(new_cap + 1) * sizeof(char *));
    if (!nl)
    {
        errno = ENOMEM;
        return false;
    }
    env_list__ = nl;
    env_cap__ = new_cap;
    env_list__[env_cnt__] = 0;
    environ = env_list__;
    return true;
}
static int env_locate_idx(const char *name, usize nlen)
{
    for (int i = 0; i < env_cnt__; i++)
    {
        const char *e = env_list__[i];
        if (e && strncmp(e, name, nlen) == 0 && e[nlen] == '=')
            return i;
    }
    return -1;
}
static int setenv_locked(const char *name, const char *value, int overwrite)
{
    usize nlen = strlen(name);
    usize vlen = strlen(value);
    int idx = env_locate_idx(name, nlen);
    if (idx >= 0 && !overwrite)
        return 0;
    char *entry = (char *)malloc(nlen + 1 + vlen + 1);
    if (!entry)
    {
        errno = ENOMEM;
        return -1;
    }
    memcpy(entry, name, nlen);
    entry[nlen] = '=';
    memcpy(entry + nlen + 1, value, vlen + 1);
    if (idx >= 0)
    {
        free(env_list__[idx]);
        env_list__[idx] = entry;
        return 0;
    }
    if (!env_ensure_cap(env_cnt__ + 1))
    {
        free(entry);
        return -1;
    }
    env_list__[env_cnt__++] = entry;
    env_list__[env_cnt__] = 0;
    return 0;
}
static void init_env_defaults_locked(void)
{
    if (is_env_init__)
        return;
    is_env_init__ = true;
    char uname[32] = {0};
    getusername(uname, sizeof(uname));
    if (uname[0] == '\0')
        strcpy(uname, (getuid() == 0) ? "root" : "Common");
    setenv_locked("PATH", "/usr/bin:/bin:/System/Commands", 1);
    setenv_locked("OS", "TriestaOS", 1);
    setenv_locked("SHELL", "/bin/sh", 1);
    setenv_locked("TERM", "triesta-term", 1);
    setenv_locked("USER", uname, 1);
    char home_buf[64];
    snprintf(home_buf, sizeof(home_buf), "/Users/%s", uname);
    setenv_locked("HOME", home_buf, 1);
}
void __libc_init_environ(char **envp)
{
    lock_env();
    for (int i = 0; i < env_cnt__; i++)
        free(env_list__[i]);
    env_cnt__ = 0;
    if (env_list__)
        env_list__[0] = 0;
    else
        environ = empty_env__;
    is_env_init__ = true;
    if (!envp)
    {
        is_env_init__ = false;
        init_env_defaults_locked();
        unlock_env();
        return;
    }
    for (int i = 0; envp[i]; i++)
    {
        const char *eq = strchr(envp[i], '=');
        if (!eq || eq == envp[i])
            continue;
        usize klen = (usize)(eq - envp[i]);
        char *kbuf = (char *)malloc(klen + 1);
        if (!kbuf)
            break;
        memcpy(kbuf, envp[i], klen);
        kbuf[klen] = '\0';
        setenv_locked(kbuf, eq + 1, 1);
        free(kbuf);
    }
    unlock_env();
}
char *getenv(const char *name)
{
    if (!name || name[0] == '\0' || strchr(name, '='))
        return 0;
    lock_env();
    init_env_defaults_locked();
    usize nlen = strlen(name);
    int idx = env_locate_idx(name, nlen);
    char *res = (idx < 0) ? 0 : (env_list__[idx] + nlen + 1);
    unlock_env();
    return res;
}
int putenv(char *string)
{
    if (!string || string[0] == '\0')
    {
        errno = EINVAL;
        return -1;
    }
    const char *eq = strchr(string, '=');
    if (!eq)
        return unsetenv(string);
    usize klen = (usize)(eq - string);
    if (klen == 0)
    {
        errno = EINVAL;
        return -1;
    }
    char *kbuf = (char *)malloc(klen + 1);
    if (!kbuf)
    {
        errno = ENOMEM;
        return -1;
    }
    memcpy(kbuf, string, klen);
    kbuf[klen] = '\0';
    int rc = setenv(kbuf, eq + 1, 1);
    free(kbuf);
    return rc;
}
int setenv(const char *name, const char *value, int overwrite)
{
    if (!name || name[0] == '\0' || strchr(name, '='))
    {
        errno = EINVAL;
        return -1;
    }
    if (!value)
        value = "";
    lock_env();
    if (!is_env_init__ && strcmp(name, "PATH") != 0 && strcmp(name, "USER") != 0)
        init_env_defaults_locked();
    int rc = setenv_locked(name, value, overwrite);
    unlock_env();
    return rc;
}
int unsetenv(const char *name)
{
    if (!name || name[0] == '\0' || strchr(name, '='))
    {
        errno = EINVAL;
        return -1;
    }
    lock_env();
    init_env_defaults_locked();
    usize nlen = strlen(name);
    int idx = env_locate_idx(name, nlen);
    if (idx < 0)
    {
        unlock_env();
        return 0;
    }
    free(env_list__[idx]);
    for (int j = idx; j < env_cnt__ - 1; j++)
        env_list__[j] = env_list__[j + 1];
    env_cnt__--;
    env_list__[env_cnt__] = 0;
    unlock_env();
    return 0;
}
void setprogname(const char *progname)
{
    if (!progname || !*progname)
    {
        progname__ = "";
        __progname = (char *)"";
        return;
    }
    const char *slash = strrchr(progname, '/');
    const char *bslash = strrchr(progname, '\\');
    const char *base = slash;
    if (bslash && (!base || bslash > base))
        base = bslash;
    base = base ? (base + 1) : progname;
    progname__ = base;
    __progname = (char *)base;
}
const char *getprogname(void) { return progname__ ? progname__ : __progname; }

// end