// realpath.c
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
    bool quiet = false;
    bool end_opts = false;
    const char *paths[128];
    int npaths = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (!end_opts && strcmp(a, "--") == 0)
        {
            end_opts = true;
            continue;
        }
        if (!end_opts && is_help_flag(a))
        {
            static const char *const usage[] = {"realpath [-q] <file...>"};
            static const struct cmd_opt_doc opts[] = {{"-q", "suppress error messages"}};
            static const struct cmd_help_spec spec = {"realpath", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'q')
                    quiet = true;
            }
            continue;
        }
        if (npaths < 128)
            paths[npaths++] = a;
    }
    if (npaths == 0)
    {
        cmd__usage_err("realpath", "missing operand");
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < npaths; i++)
    {
        char out[1024];
        if (!realpath(paths[i], out))
        {
            if (!quiet)
                cmd__err_errno("realpath", errno, "'%s'", paths[i]);
            ret = 1;
            continue;
        }
        printf("%s\n", out);
    }
    return ret;
}

// end