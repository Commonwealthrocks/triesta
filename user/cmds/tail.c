// tail.c
// last updated: 29/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define MAX_TAIL_LINES 512
#define MAX_LINE_LEN 512
static void print_help(void)
{
    static const char *const usage[] = {"tail [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-n, /n <lines>", "output the last <lines> lines instead of 10"},
        {"-<lines>, /<lines>", "output the last <lines> lines (e.g. -5, /20)"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"tail", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static void tail_stream_from(int fd, int start_line)
{
    u8 ch = 0;
    int line_no = 1;
    while (read(fd, &ch, 1) == 1)
    {
        if (line_no >= start_line)
            putchar((int)ch);
        if (ch == '\n')
            line_no++;
    }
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
    if (max_lines > MAX_TAIL_LINES)
        max_lines = MAX_TAIL_LINES;
    static char lines__[MAX_TAIL_LINES][MAX_LINE_LEN];
    int count = 0;
    int head = 0;
    char current[MAX_LINE_LEN];
    int pos = 0;
    u8 ch = 0;
    while (read(fd, &ch, 1) == 1)
    {
        if (ch == '\r')
            continue;
        if (ch == '\n')
        {
            current[pos] = '\0';
            strncpy(lines__[head], current, MAX_LINE_LEN - 1);
            lines__[head][MAX_LINE_LEN - 1] = '\0';
            head = (head + 1) % max_lines;
            if (count < max_lines)
                count++;
            pos = 0;
        }
        else if (pos < MAX_LINE_LEN - 1)
            current[pos++] = (char)ch;
    }
    if (pos > 0)
    {
        current[pos] = '\0';
        strncpy(lines__[head], current, MAX_LINE_LEN - 1);
        lines__[head][MAX_LINE_LEN - 1] = '\0';
        head = (head + 1) % max_lines;
        if (count < max_lines)
            count++;
    }
    int start = (count < max_lines) ? 0 : head;
    for (int i = 0; i < count; i++)
    {
        int idx = (start + i) % max_lines;
        printf("%s\n", lines__[idx]);
    }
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
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
        if ((strcmp(arg, "-n") == 0 || strcmp(arg, "/n") == 0 || strcmp(arg, "/lines") == 0) && i + 1 < argc)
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
        else if ((arg[0] == '-' || arg[0] == '/') && arg[1] >= '0' && arg[1] <= '9')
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