// touch.c
// last updated: 02/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include <utime.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"touch [options] <file...>"};
    static const struct cmd_opt_doc opts[] = {
        {"-c, /c, /no-create", "do not create any files"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"touch", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool is_no_create = false;
    bool end_opts = false;
    const char *files[256];
    int nfiles = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (!end_opts && strcmp(arg, "--") == 0)
        {
            end_opts = true;
            continue;
        }
        if (!end_opts && is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (!end_opts && (cmd__match_slash_ci(arg, "c") || cmd__match_slash_ci(arg, "no-create") || strcmp(arg, "--no-create") == 0))
        {
            is_no_create = true;
            continue;
        }
        if (!end_opts && arg[0] == '-' && arg[1] != '\0' && arg[1] != '-')
        {
            for (int k = 1; arg[k]; k++)
            {
                if (arg[k] == 'c')
                    is_no_create = true;
                else if (arg[k] == 'r' || arg[k] == 't' || arg[k] == 'd')
                {
                    if (!arg[k + 1] && i + 1 < argc)
                        i++;
                    break;
                }
            }
            continue;
        }
        if (nfiles < 256)
            files[nfiles++] = arg;
    }
    if (nfiles == 0)
    {
        cmd__usage_err("touch", "missing file operand");
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < nfiles; i++)
    {
        const char *path = files[i];
        struct stat st;
        if (stat(path, &st) == 0)
        {
            if (utime(path, NULL) != 0)
            {
                cmd__err_errno_line("touch", errno, "cannot update timestamps on '%s'", path);
                ret = 1;
            }
        }
        else if (!is_no_create)
        {
            int wfd = open(path, O_WRONLY | O_CREAT, 0666);
            if (wfd < 0)
            {
                cmd__err_errno_line("touch", errno, "cannot touch '%s'", path);
                ret = 1;
            }
            else
                close(wfd);
        }
    }
    if (ret != 0)
        fprintf(stderr, "\n");
    return ret;
}

// end