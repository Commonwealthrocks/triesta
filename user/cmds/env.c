// env.c
// last updated: 02/12/2026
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
        {"-u, /u, /unset <name>", "remove variable from the environment"},
        {"-h, --help, /?, /h", "display this help and exit"}};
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
        if ((strcmp(arg, "-u") == 0 || cmd__match_slash_ci(arg, "u") || cmd__match_slash_ci(arg, "unset")) && i + 1 < argc)
            unsetenv(argv[++i]);
        else if (strchr(arg, '='))
        {
            char var[64];
            char *eq = strchr(arg, '=');
            int klen = (int)(eq - arg);
            if (klen > 63)
                klen = 63;
            strncpy(var, arg, (usize)klen);
            var[klen] = '\0';
            setenv(var, eq + 1, 1);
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
    char full_cmd[1024] = {0};
    for (int i = cmd_idx; i < argc; i++)
    {
        if (i > cmd_idx)
            strncat(full_cmd, " ", sizeof(full_cmd) - strlen(full_cmd) - 1);
        strncat(full_cmd, argv[i], sizeof(full_cmd) - strlen(full_cmd) - 1);
    }
    return exec2(argv[cmd_idx], full_cmd);
}

// end