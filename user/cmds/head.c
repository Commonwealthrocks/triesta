// head.c
// last updated: 27/12/2026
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
        {"-n [-]<lines>", "print first <lines> lines (or all but last N with -N)"},
        {"-c [-]<bytes>", "print first <bytes> bytes (or all but last N with -N)"},
        {"-<lines>", "print the first <lines> lines (ex. -5, -20)"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"head", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static void head_stream_all_but_bytes(int fd, usize omit_bytes)
{
    usize total = 0;
    char *all = cmd__read_all_fd(fd, &total);
    if (!all)
        return;
    if (total > omit_bytes)
        fwrite(all, 1, total - omit_bytes, stdout);
    free(all);
}
static void head_stream_all_but_lines(int fd, usize omit_lines)
{
    usize total = 0;
    char *all = cmd__read_all_fd(fd, &total);
    if (!all)
        return;
    if (omit_lines == 0)
    {
        if (total > 0)
            fwrite(all, 1, total, stdout);
        free(all);
        return;
    }
    usize line_cnt = 0;
    for (usize i = 0; i < total; i++)
    {
        if (all[i] == '\n')
            line_cnt++;
    }
    if (total > 0 && all[total - 1] != '\n')
        line_cnt++;
    if (line_cnt > omit_lines)
    {
        usize keep = line_cnt - omit_lines;
        usize emitted = 0;
        usize end = 0;
        while (end < total && emitted < keep)
        {
            if (all[end] == '\n')
                emitted++;
            end++;
        }
        if (end > 0)
            fwrite(all, 1, end, stdout);
    }
    free(all);
}
static void head_stream(int fd, int max_lines, bool is_neg_lines, int max_bytes, bool is_neg_bytes)
{
    if (is_neg_bytes)
    {
        head_stream_all_but_bytes(fd, (usize)(max_bytes > 0 ? max_bytes : 0));
        return;
    }
    if (is_neg_lines)
    {
        head_stream_all_but_lines(fd, (usize)(max_lines > 0 ? max_lines : 0));
        return;
    }
    u8 buf[8192];
    if (max_bytes >= 0)
    {
        int rem = max_bytes;
        while (rem > 0)
        {
            usize ask = ((usize)rem < sizeof(buf)) ? (usize)rem : sizeof(buf);
            isize r = read(fd, buf, ask);
            if (r <= 0)
                break;
            fwrite(buf, 1, (usize)r, stdout);
            rem -= (int)r;
        }
        return;
    }
    int lines = 0;
    while (lines < max_lines)
    {
        isize r = read(fd, buf, sizeof(buf));
        if (r <= 0)
            break;
        isize emit = 0;
        while (emit < r && lines < max_lines)
        {
            if (buf[emit] == '\n')
                lines++;
            emit++;
        }
        if (emit > 0)
            fwrite(buf, 1, (usize)emit, stdout);
    }
}
int main(int argc, char **argv)
{
    int max_lines = 10;
    bool is_neg_lines = false;
    int max_bytes = -1;
    bool is_neg_bytes = false;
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
        if (is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-n") == 0 && i + 1 < argc)
        {
            const char *v = argv[++i];
            is_neg_lines = (v[0] == '-');
            max_lines = atoi(is_neg_lines ? (v + 1) : v);
            max_bytes = -1;
            is_neg_bytes = false;
        }
        else if (arg[0] == '-' && arg[1] == 'n' && (arg[2] == '-' || (arg[2] >= '0' && arg[2] <= '9')))
        {
            const char *v = arg + 2;
            is_neg_lines = (v[0] == '-');
            max_lines = atoi(is_neg_lines ? (v + 1) : v);
            max_bytes = -1;
            is_neg_bytes = false;
        }
        else if (strcmp(arg, "-c") == 0 && i + 1 < argc)
        {
            const char *v = argv[++i];
            is_neg_bytes = (v[0] == '-');
            max_bytes = atoi(is_neg_bytes ? (v + 1) : v);
            is_neg_lines = false;
        }
        else if (arg[0] == '-' && arg[1] == 'c' && (arg[2] == '-' || (arg[2] >= '0' && arg[2] <= '9')))
        {
            const char *v = arg + 2;
            is_neg_bytes = (v[0] == '-');
            max_bytes = atoi(is_neg_bytes ? (v + 1) : v);
            is_neg_lines = false;
        }
        else if (arg[0] == '-' && arg[1] >= '0' && arg[1] <= '9')
        {
            max_lines = atoi(arg + 1);
            is_neg_lines = false;
            max_bytes = -1;
            is_neg_bytes = false;
        }
        else
        {
            files_start = i;
            break;
        }
    }
    if (files_start == 0)
    {
        head_stream(0, max_lines, is_neg_lines, max_bytes, is_neg_bytes);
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
        head_stream(fd, max_lines, is_neg_lines, max_bytes, is_neg_bytes);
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