// readlink.c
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
    bool is_canon = false;
    bool no_nl = false;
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
            static const char *const usage[] = {"readlink [-f|-e|-m] [-n] <file...>"};
            static const struct cmd_opt_doc opts[] = {
                {"-f, -e, -m", "canonicalize path"},
                {"-n", "do not output trailing newline"}};
            static const struct cmd_help_spec spec = {"readlink", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'f' || a[k] == 'e' || a[k] == 'm')
                    is_canon = true;
                else if (a[k] == 'n')
                    no_nl = true;
            }
            continue;
        }
        paths[npaths++] = a;
    }
    if (npaths == 0)
    {
        free(paths);
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < npaths; i++)
    {
        char out[PATH_MAX];
        if (is_canon)
        {
            if (!realpath(paths[i], out))
            {
                ret = 1;
                continue;
            }
        }
        else
        {
            ssize_t n = readlink(paths[i], out, sizeof(out) - 1);
            if (n < 0)
            {
                ret = 1;
                continue;
            }
            out[n] = '\0';
        }
        fputs(out, stdout);
        if (!no_nl || i + 1 < npaths)
            putchar('\n');
    }
    free(paths);
    return ret;
}

// end