// tee.c
// last updated: 26/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define MAX_OUT_FILES 16
static void print_help(void)
{
    static const char *const usage[] = {"tee [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, --append", "append to files, do not overwrite"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"tee", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool is_append = false;
    int files_start = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-a") == 0 || strcmp(arg, "--append") == 0)
            is_append = true;
        else
        {
            files_start = i;
            break;
        }
    }
    int *file_fds = (int *)malloc(sizeof(int) * (usize)(argc > 1 ? argc : 1));
    if (!file_fds)
    {
        cmd__err_errno("tee", ENOMEM, "out of memory");
        return 1;
    }
    int num_fds = 0;
    int open_flags = O_WRONLY | O_CREAT | (is_append ? O_APPEND : O_TRUNC);
    if (files_start > 0)
    {
        bool had_err = false;
        for (int i = files_start; i < argc; i++)
        {
            int fd = open(argv[i], open_flags, 0666);
            if (fd >= 0)
                file_fds[num_fds++] = fd;
            else
            {
                cmd__err_errno_line("tee", errno, "'%s'", argv[i]);
                had_err = true;
            }
        }
        if (had_err)
            fprintf(stderr, "\n");
    }
    u8 buf[4096];
    int n;
    while ((n = read(0, buf, sizeof(buf))) > 0)
    {
        write(1, buf, n);
        for (int i = 0; i < num_fds; i++)
            write(file_fds[i], buf, n);
    }
    for (int i = 0; i < num_fds; i++)
        close(file_fds[i]);
    free(file_fds);
    return 0;
}

// end