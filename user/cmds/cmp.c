// cmp.c
// last updated: 29/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include "cmd_common.h"
static FILE *open_or_stdin(const char *path)
{
    if (strcmp(path, "-") == 0)
        return stdin;
    return fopen(path, "rb");
}
int main(int argc, char **argv)
{
    bool is_silent = false;
    bool is_verbose = false;
    bool end_opts = false;
    const char *files[2] = {NULL, NULL};
    int nfiles = 0;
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
            static const char *const usage[] = {"cmp [-l | -s] <file1> [file2]"};
            static const struct cmd_opt_doc opts[] = {
                {"-l", "output byte number and differing byte values"},
                {"-s", "quiet; return exit status only"}};
            static const struct cmd_help_spec spec = {"cmp", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 's' || a[k] == 'q')
                    is_silent = true;
                else if (a[k] == 'l')
                    is_verbose = true;
            }
            continue;
        }
        if (nfiles < 2)
            files[nfiles++] = a;
    }
    if (nfiles < 1)
    {
        if (!is_silent)
            cmd__usage_err("cmp", "missing operand");
        return 2;
    }
    const char *f1p = files[0];
    const char *f2p = (nfiles >= 2) ? files[1] : "-";
    FILE *f1 = open_or_stdin(f1p);
    if (!f1)
    {
        if (!is_silent)
            cmd__err_errno("cmp", errno, "%s", f1p);
        return 2;
    }
    FILE *f2 = open_or_stdin(f2p);
    if (!f2)
    {
        if (!is_silent)
            cmd__err_errno("cmp", errno, "%s", f2p);
        if (f1 != stdin)
            fclose(f1);
        return 2;
    }
    u64 byte_no = 0;
    u64 line_no = 1;
    int diff = 0;
    for (;;)
    {
        int c1 = fgetc(f1);
        int c2 = fgetc(f2);
        if (c1 == EOF && c2 == EOF)
            break;
        byte_no++;
        if (c1 == EOF || c2 == EOF)
        {
            if (!is_silent)
                fprintf(stderr, "cmp: EOF on %s\n", (c1 == EOF) ? f1p : f2p);
            diff = 1;
            break;
        }
        if (c1 != c2)
        {
            diff = 1;
            if (is_verbose)
            {
                printf("%llu %o %o\n", (unsigned long long)byte_no, (unsigned)c1, (unsigned)c2);
            }
            else
            {
                if (!is_silent)
                    printf("%s %s differ: byte %llu, line %llu\n", f1p, f2p, (unsigned long long)byte_no, (unsigned long long)line_no);
                break;
            }
        }
        if (c1 == '\n')
            line_no++;
    }
    if (f1 != stdin)
        fclose(f1);
    if (f2 != stdin)
        fclose(f2);
    return diff;
}

// end