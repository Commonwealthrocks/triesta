// head.c
// last updated: 29/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"head [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-n, /n <lines>", "print the first <lines> lines instead of 10"},
        {"-<lines>, /<lines>", "print the first <lines> lines (e.g. -5, /20)"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"head", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static void head_stream(int fd, int max_lines, int max_bytes)
{
    u8 ch = 0;
    if (max_bytes >= 0)
    {
        int n = 0;
        while (n < max_bytes && read(fd, &ch, 1) == 1)
        {
            putchar((int)ch);
            n++;
        }
        return;
    }
    int lines = 0;
    while (lines < max_lines && read(fd, &ch, 1) == 1)
    {
        putchar((int)ch);
        if (ch == '\n')
            lines++;
    }
}
int main(int argc, char **argv)
{
    int max_lines = 10;
    int max_bytes = -1;
    int files_start = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (strcmp(arg, "--") == 0)
        {
            if (i + 1 < argc)
                files_start = i + 1;
            break;
        }
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
        if ((strcmp(arg, "-n") == 0 || strcmp(arg, "/n") == 0 || strcmp(arg, "/lines") == 0) && i + 1 < argc)
        {
            max_lines = atoi(argv[++i]);
            max_bytes = -1;
        }
        else if (arg[0] == '-' && arg[1] == 'n' && arg[2] >= '0' && arg[2] <= '9')
        {
            max_lines = atoi(arg + 2);
            max_bytes = -1;
        }
        else if (strcmp(arg, "-c") == 0 && i + 1 < argc)
        {
            max_bytes = atoi(argv[++i]);
        }
        else if (arg[0] == '-' && arg[1] == 'c' && arg[2] >= '0' && arg[2] <= '9')
        {
            max_bytes = atoi(arg + 2);
        }
        else if ((arg[0] == '-' || arg[0] == '/') && arg[1] >= '0' && arg[1] <= '9')
        {
            max_lines = atoi(arg + 1);
            max_bytes = -1;
        }
        else
        {
            files_start = i;
            break;
        }
    }
    if (files_start == 0)
    {
        head_stream(0, max_lines, max_bytes);
        return 0;
    }
    bool is_multi = (argc - files_start > 1);
    bool had_err = false;
    for (int i = files_start; i < argc; i++)
    {
        const char *path = argv[i];
        int fd = 0;
        if (strcmp(path, "-") != 0)
        {
            fd = open(path, 0);
            if (fd < 0)
            {
                cmd__err_errno_line("head", errno, "cannot open '%s' for reading", path);
                had_err = true;
                continue;
            }
            struct stat st;
            if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
            {
                cmd__err_errno_line("head", EISDIR, "error reading '%s'", path);
                had_err = true;
                close(fd);
                continue;
            }
        }
        if (is_multi)
            printf("==> %s <==\n", path);
        head_stream(fd, max_lines, max_bytes);
        if (fd != 0)
            close(fd);
        if (is_multi && i < argc - 1)
            printf("\n");
    }
    if (had_err)
        fprintf(stderr, "\n");
    return had_err ? 1 : 0;
}

// end