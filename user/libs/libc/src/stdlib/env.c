// env.c
// last updated: 17/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#define MAX_ENV 64
static char env_keys__[MAX_ENV][64];
static char env_values__[MAX_ENV][256];
static char *env_ptrs__[MAX_ENV + 1];
static char env_entries__[MAX_ENV][320];
static int env_cnt__ = 0;
static bool is_env_init__ = false;
char **environ = env_ptrs__;
char *__progname = (char *)"triesta";
static const char *progname__ = 0;
static void init_env_defaults(void)
{
    if (is_env_init__)
        return;
    is_env_init__ = true;
    char uname[32] = {0};
    getusername(uname, sizeof(uname));
    if (uname[0] == '\0')
        strcpy(uname, (getuid() == 0) ? "root" : "Common");
    setenv("PATH", "/usr/bin:/bin:/System/Commands", 1);
    setenv("OS", "TriestaOS", 1);
    setenv("SHELL", "/bin/sh", 1);
    setenv("TERM", "triesta-term", 1);
    setenv("USER", uname, 1);
    char home_buf[64];
    snprintf(home_buf, sizeof(home_buf), "/Users/%s", uname);
    setenv("HOME", home_buf, 1);
}
void __libc_init_environ(char **envp)
{
    env_cnt__ = 0;
    env_ptrs__[0] = 0;
    is_env_init__ = true;
    if (!envp)
    {
        is_env_init__ = false;
        init_env_defaults();
        return;
    }
    for (int i = 0; envp[i] && env_cnt__ < MAX_ENV; i++)
    {
        const char *eq = strchr(envp[i], '=');
        if (!eq || eq == envp[i])
            continue;
        usize klen = (usize)(eq - envp[i]);
        if (klen >= sizeof(env_keys__[0]))
            klen = sizeof(env_keys__[0]) - 1;
        char kbuf[64];
        memcpy(kbuf, envp[i], klen);
        kbuf[klen] = '\0';
        setenv(kbuf, eq + 1, 1);
    }
}
char *getenv(const char *name)
{
    if (!name || name[0] == '\0')
        return 0;
    init_env_defaults();
    for (int i = 0; i < env_cnt__; i++)
        if (strcmp(env_keys__[i], name) == 0)
            return env_values__[i];
    return 0;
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
    if (klen == 0 || klen >= 64)
    {
        errno = EINVAL;
        return -1;
    }
    char kbuf[64];
    memcpy(kbuf, string, klen);
    kbuf[klen] = '\0';
    return setenv(kbuf, eq + 1, 1);
}
int setenv(const char *name, const char *value, int overwrite)
{
    if (!name || name[0] == '\0' || strchr(name, '='))
        return -1;
    if (!value)
        value = "";
    if (!is_env_init__ && strcmp(name, "PATH") != 0 && strcmp(name, "USER") != 0)
        init_env_defaults();
    for (int i = 0; i < env_cnt__; i++)
    {
        if (strcmp(env_keys__[i], name) == 0)
        {
            if (!overwrite)
                return 0;
            strncpy(env_values__[i], value, sizeof(env_values__[i]) - 1);
            env_values__[i][sizeof(env_values__[i]) - 1] = '\0';
            snprintf(env_entries__[i], sizeof(env_entries__[i]), "%s=%s", env_keys__[i], env_values__[i]);
            env_ptrs__[i] = env_entries__[i];
            return 0;
        }
    }
    if (env_cnt__ >= MAX_ENV)
        return -1;
    strncpy(env_keys__[env_cnt__], name, sizeof(env_keys__[env_cnt__]) - 1);
    env_keys__[env_cnt__][sizeof(env_keys__[env_cnt__]) - 1] = '\0';
    strncpy(env_values__[env_cnt__], value, sizeof(env_values__[env_cnt__]) - 1);
    env_values__[env_cnt__][sizeof(env_values__[env_cnt__]) - 1] = '\0';
    snprintf(env_entries__[env_cnt__], sizeof(env_entries__[env_cnt__]), "%s=%s", env_keys__[env_cnt__], env_values__[env_cnt__]);
    env_ptrs__[env_cnt__] = env_entries__[env_cnt__];
    env_cnt__++;
    env_ptrs__[env_cnt__] = 0;
    return 0;
}
int unsetenv(const char *name)
{
    if (!name || name[0] == '\0' || strchr(name, '='))
        return -1;
    init_env_defaults();
    for (int i = 0; i < env_cnt__; i++)
    {
        if (strcmp(env_keys__[i], name) == 0)
        {
            for (int j = i; j < env_cnt__ - 1; j++)
            {
                strcpy(env_keys__[j], env_keys__[j + 1]);
                strcpy(env_values__[j], env_values__[j + 1]);
                strcpy(env_entries__[j], env_entries__[j + 1]);
                env_ptrs__[j] = env_entries__[j];
            }
            env_cnt__--;
            env_ptrs__[env_cnt__] = 0;
            return 0;
        }
    }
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