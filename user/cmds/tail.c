// tail.c
// last updated: 26/12/2026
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
    static const char *const usage[] = {"tail [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-n <lines>", "output the last <lines> lines instead of 10"},
        {"-<lines>", "output the last <lines> lines (e.g. -5, -20)"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"tail", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static void tail_stream_from(int fd, int start_line)
{
    u8 buf[8192];
    int line_no = 1;
    for (;;)
    {
        isize r = read(fd, buf, sizeof(buf));
        if (r <= 0)
            break;
        for (isize i = 0; i < r; i++)
        {
            if (line_no >= start_line)
                putchar((int)buf[i]);
            if (buf[i] == '\n')
                line_no++;
        }
    }
}
static void tail_push_line(char **ring, usize *lens, int max_lines, int *head, int *count, const char *cur, usize len)
{
    char *copy = (char *)malloc(len + 1);
    if (!copy)
        return;
    if (len > 0)
        memcpy(copy, cur, len);
    copy[len] = '\0';
    free(ring[*head]);
    ring[*head] = copy;
    lens[*head] = len;
    *head = (*head + 1) % max_lines;
    if (*count < max_lines)
        (*count)++;
}
static void tail_stream(int fd, int max_lines, bool is_from_start)
{
    if (is_from_start)
    {
        tail_stream_from(fd, max_lines);
        return;
    }
    if (max_lines <= 0)
        return;
    char **ring = (char **)calloc((usize)max_lines, sizeof(char *));
    usize *lens = (usize *)calloc((usize)max_lines, sizeof(usize));
    if (!ring || !lens)
    {
        free(ring);
        free(lens);
        return;
    }
    int count = 0;
    int head = 0;
    usize cur_cap = 256;
    usize cur_len = 0;
    char *cur = (char *)malloc(cur_cap);
    if (!cur)
    {
        free(ring);
        free(lens);
        return;
    }
    u8 rbuf[8192];
    for (;;)
    {
        isize r = read(fd, rbuf, sizeof(rbuf));
        if (r <= 0)
            break;
        for (isize i = 0; i < r; i++)
        {
            u8 ch = rbuf[i];
            if (ch == '\r')
                continue;
            if (ch == '\n')
            {
                tail_push_line(ring, lens, max_lines, &head, &count, cur, cur_len);
                cur_len = 0;
            }
            else
            {
                if (cur_len + 2 > cur_cap)
                {
                    usize ncap = cur_cap * 2;
                    char *nc = (char *)realloc(cur, ncap);
                    if (!nc)
                        continue;
                    cur = nc;
                    cur_cap = ncap;
                }
                cur[cur_len++] = (char)ch;
            }
        }
    }
    if (cur_len > 0)
        tail_push_line(ring, lens, max_lines, &head, &count, cur, cur_len);
    free(cur);
    int start = (count < max_lines) ? 0 : head;
    for (int i = 0; i < count; i++)
    {
        int idx = (start + i) % max_lines;
        if (ring[idx])
        {
            fwrite(ring[idx], 1, lens[idx], stdout);
            putchar('\n');
        }
    }
    for (int i = 0; i < max_lines; i++)
        free(ring[i]);
    free(ring);
    free(lens);
}
int main(int argc, char **argv)
{
    int max_lines = 10;
    bool is_from_start = false;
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
            is_from_start = (v[0] == '+');
            max_lines = atoi(is_from_start ? v + 1 : v);
        }
        else if (arg[0] == '-' && arg[1] == 'n' && (arg[2] == '+' || (arg[2] >= '0' && arg[2] <= '9')))
        {
            const char *v = arg + 2;
            is_from_start = (v[0] == '+');
            max_lines = atoi(is_from_start ? v + 1 : v);
        }
        else if (arg[0] == '-' && arg[1] >= '0' && arg[1] <= '9')
        {
            is_from_start = false;
            max_lines = atoi(arg + 1);
        }
        else if (arg[0] == '+' && arg[1] >= '0' && arg[1] <= '9')
        {
            is_from_start = true;
            max_lines = atoi(arg + 1);
        }
        else
        {
            files_start = i;
            break;
        }
    }
    if (files_start == 0)
    {
        tail_stream(0, max_lines, is_from_start);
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
                cmd__err_errno_line("tail", errno, "cannot open '%s' for reading", path);
                had_err = true;
                continue;
            }
            struct stat st;
            if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
            {
                cmd__err_errno_line("tail", EISDIR, "error reading '%s'", path);
                had_err = true;
                close(fd);
                continue;
            }
        }
        if (is_multi)
            printf("==> %s <==\n", path);
        tail_stream(fd, max_lines, is_from_start);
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