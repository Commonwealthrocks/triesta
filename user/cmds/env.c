// env.c
// last updated: 26/12/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"env [options] [NAME=VALUE...] [command [args...]]"};
    static const struct cmd_opt_doc opts[] = {
        {"-i, -", "start with an empty environment"},
        {"-u <name>", "remove variable from the environment"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"env", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static void clear_env_all(void)
{
    while (environ && environ[0])
    {
        const char *eq = strchr(environ[0], '=');
        usize klen = eq ? (usize)(eq - environ[0]) : strlen(environ[0]);
        char *key = (char *)malloc(klen + 1);
        if (!key)
            break;
        memcpy(key, environ[0], klen);
        key[klen] = '\0';
        unsetenv(key);
        free(key);
    }
}
int main(int argc, char **argv)
{
    int cmd_idx = -1;
    bool opts_done = false;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (!opts_done && is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (!opts_done && strcmp(arg, "--") == 0)
        {
            opts_done = true;
            continue;
        }
        if (!opts_done && (strcmp(arg, "-i") == 0 || strcmp(arg, "-") == 0))
        {
            clear_env_all();
            continue;
        }
        if (!opts_done && strcmp(arg, "-u") == 0 && i + 1 < argc)
        {
            unsetenv(argv[++i]);
            continue;
        }
        if (strchr(arg, '='))
        {
            char *eq = strchr(arg, '=');
            usize klen = (usize)(eq - arg);
            char *var = (char *)malloc(klen + 1);
            if (var)
            {
                memcpy(var, arg, klen);
                var[klen] = '\0';
                setenv(var, eq + 1, 1);
                free(var);
            }
            continue;
        }
        cmd_idx = i;
        break;
    }
    if (cmd_idx == -1)
    {
        for (char **e = environ; e && *e; e++)
            printf("%s\n", *e);
        return 0;
    }
    execvp(argv[cmd_idx], &argv[cmd_idx]);
    int err = errno;
    fprintf(stderr, "env: %s: %s\n", argv[cmd_idx], strerror(err));
    return (err == ENOENT) ? 127 : 126;
}

// end