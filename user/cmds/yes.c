// yes.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
static void print_usage(void)
{
    static const char *const usage[] = {"yes [string...]"};
    static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"yes", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    int arg_start = 1;
    if (argc > 1 && is_help_flag(argv[1]))
    {
        print_usage();
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "--") == 0)
        arg_start = 2;
    signal(SIGPIPE, SIG_DFL);
    usize line_len = 0;
    char *line = NULL;
    if (arg_start >= argc)
    {
        line = strdup("y\n");
        line_len = 2;
    }
    else
    {
        for (int i = arg_start; i < argc; i++)
            line_len += strlen(argv[i]) + 1;
        line = (char *)malloc(line_len + 1);
        if (!line)
            return 1;
        usize pos = 0;
        for (int i = arg_start; i < argc; i++)
        {
            usize l = strlen(argv[i]);
            memcpy(line + pos, argv[i], l);
            pos += l;
            line[pos++] = (i + 1 < argc) ? ' ' : '\n';
        }
        line[pos] = '\0';
    }
    if (!line)
        return 1;
    usize buf_cap = 8192;
    if (line_len > buf_cap)
        buf_cap = line_len;
    char *buf = (char *)malloc(buf_cap);
    if (!buf)
    {
        free(line);
        return 1;
    }
    usize filled = 0;
    while (filled + line_len <= buf_cap)
    {
        memcpy(buf + filled, line, line_len);
        filled += line_len;
    }
    if (filled == 0)
    {
        memcpy(buf, line, line_len);
        filled = line_len;
    }
    for (;;)
    {
        usize off = 0;
        while (off < filled)
        {
            isize w = write(1, buf + off, filled - off);
            if (w <= 0)
            {
                free(buf);
                free(line);
                return 0;
            }
            off += (usize)w;
        }
    }
}

// end