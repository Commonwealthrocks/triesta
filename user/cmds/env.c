// env.c
// last updated: 17/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_help(void)
{
    printf("Usage: env [options] [NAME=VALUE...] [command [args...]]\n");
    printf("Set each NAME to VALUE in the environment and run COMMAND.\n");
    printf("If no command is specified, print the resulting environment.\n\n");
    printf("Options (supports both UNIX - and DOS / flags):\n");
    printf("  -u, /u, /unset <name>   remove variable from the environment\n");
    printf("  -h, --help, /?          display this help and exit\n\n");
}
int main(int argc, char **argv)
{
    int cmd_idx = -1;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
        if ((strcmp(arg, "-u") == 0 || strcmp(arg, "/u") == 0 || strcmp(arg, "/unset") == 0) && i + 1 < argc)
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