// realpath.c
// last updated: 26/12/2026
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
    const char **paths = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!paths)
        return 1;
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
        paths[npaths++] = a;
    }
    if (npaths == 0)
    {
        free(paths);
        cmd__usage_err("realpath", "missing operand");
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < npaths; i++)
    {
        char out[PATH_MAX];
        if (!realpath(paths[i], out))
        {
            if (!quiet)
                cmd__err_errno("realpath", errno, "'%s'", paths[i]);
            ret = 1;
            continue;
        }
        printf("%s\n", out);
    }
    free(paths);
    return ret;
}

// end