// pwd.c
// last updated: 29/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    bool is_phys = false;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"pwd [-L | -P]"};
            static const struct cmd_opt_doc opts[] = {
                {"-L", "use PWD from environment if valid"},
                {"-P", "avoid all symlinks"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"pwd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (strcmp(argv[i], "-P") == 0)
            is_phys = true;
        else if (strcmp(argv[i], "-L") == 0)
            is_phys = false;
    }
    char cwd[1024];
    if (!is_phys)
    {
        const char *env_pwd = getenv("PWD");
        if (env_pwd && env_pwd[0] == '/')
        {
            printf("%s\n", env_pwd);
            return 0;
        }
    }
    if (!getcwd(cwd, sizeof(cwd)))
    {
        cmd__err_errno("pwd", errno, "cannot get current directory");
        return 1;
    }
    printf("%s\n", cwd);
    return 0;
}

// end