// env.c
// last updated: 26/12/2026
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
        {"-u <name>", "remove variable from the environment"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"env", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    int cmd_idx = -1;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-u") == 0 && i + 1 < argc)
            unsetenv(argv[++i]);
        else if (strchr(arg, '='))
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
        }
        else
        {
            cmd_idx = i;
            break;
        }
    }
    if (cmd_idx == -1)
    {
        for (char **e = environ; e && *e; e++)
            printf("%s\n", *e);
        return 0;
    }
    usize clen = 1;
    for (int i = cmd_idx; i < argc; i++)
        clen += strlen(argv[i]) + 1;
    char *full_cmd = (char *)malloc(clen);
    if (!full_cmd)
    {
        cmd__err("env", "out of memory");
        return 1;
    }
    full_cmd[0] = '\0';
    for (int i = cmd_idx; i < argc; i++)
    {
        if (i > cmd_idx)
            strcat(full_cmd, " ");
        strcat(full_cmd, argv[i]);
    }
    int rc = exec2(argv[cmd_idx], full_cmd);
    free(full_cmd);
    return rc;
}

// end