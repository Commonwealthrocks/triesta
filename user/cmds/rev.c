// rev.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <stdlib.h>
static void print_usage(void)
{
    static const char *const usage[] = {"rev [file...]"};
    static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"rev", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int rev_stream(FILE *f)
{
    usize cap = 4096;
    char *buf = (char *)malloc(cap);
    if (!buf)
        return 1;
    usize len = 0;
    for (;;)
    {
        int ch = fgetc(f);
        if (ch == EOF || ch == '\n')
        {
            if (ch == EOF && len == 0)
                break;
            bool has_cr = (len > 0 && buf[len - 1] == '\r');
            usize rev_len = has_cr ? (len - 1) : len;
            for (usize i = 0; i < rev_len / 2; i++)
            {
                char tmp = buf[i];
                buf[i] = buf[rev_len - 1 - i];
                buf[rev_len - 1 - i] = tmp;
            }
            if (len > 0 && fwrite(buf, 1, len, stdout) != len)
            {
                free(buf);
                return 1;
            }
            if (ch == '\n')
            {
                if (putchar('\n') == EOF)
                {
                    free(buf);
                    return 1;
                }
            }
            len = 0;
            if (ch == EOF)
                break;
            continue;
        }
        if (len + 1 >= cap)
        {
            usize ncap = cap * 2;
            char *nb = (char *)realloc(buf, ncap);
            if (!nb)
            {
                free(buf);
                return 1;
            }
            buf = nb;
            cap = ncap;
        }
        buf[len++] = (char)ch;
    }
    free(buf);
    return 0;
}
int main(int argc, char **argv)
{
    int arg_start = 1;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--") == 0)
        {
            arg_start = i + 1;
            break;
        }
        if (is_help_flag(argv[i]))
        {
            print_usage();
            return 0;
        }
        if (argv[i][0] == '-' && argv[i][1] != '\0')
        {
            cmd__err_line("rev", "invalid option -- '%s'", argv[i]);
            return 1;
        }
        arg_start = i;
        break;
    }
    if (arg_start >= argc)
        return rev_stream(stdin);
    int rc = 0;
    for (int i = arg_start; i < argc; i++)
    {
        if (strcmp(argv[i], "-") == 0)
        {
            if (rev_stream(stdin) != 0)
                rc = 1;
            continue;
        }
        FILE *f = fopen(argv[i], "rb");
        if (!f)
        {
            cmd__err_errno_line("rev", errno, "%s", argv[i]);
            rc = 1;
            continue;
        }
        if (rev_stream(f) != 0)
            rc = 1;
        fclose(f);
    }
    return rc;
}

// end