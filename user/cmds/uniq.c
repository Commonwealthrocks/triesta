// uniq.c
// last updated: 29/11/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include "cmd_common.h"
static bool lines_eq(const char *a, const char *b, bool ignore_case)
{
    if (!ignore_case)
        return strcmp(a, b) == 0;
    while (*a && *b)
    {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return false;
        a++;
        b++;
    }
    return *a == *b;
}
static void emit_line(FILE *out, const char *line, u64 cnt, bool show_cnt, bool only_dup, bool only_uniq)
{
    if (only_dup && cnt < 2)
        return;
    if (only_uniq && cnt > 1)
        return;
    if (show_cnt)
        fprintf(out, "%7llu %s", (unsigned long long)cnt, line);
    else
        fputs(line, out);
}
int main(int argc, char **argv)
{
    bool show_cnt = false;
    bool only_dup = false;
    bool only_uniq = false;
    bool ignore_case = false;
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
            static const char *const usage[] = {"uniq [-c] [-d] [-u] [-i] [input [output]]"};
            static const struct cmd_opt_doc opts[] = {
                {"-c", "prefix lines by number of occurrences"},
                {"-d", "only print duplicate lines"},
                {"-u", "only print unique lines"},
                {"-i", "ignore case differences"}};
            static const struct cmd_help_spec spec = {"uniq", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'c')
                    show_cnt = true;
                else if (a[k] == 'd')
                    only_dup = true;
                else if (a[k] == 'u')
                    only_uniq = true;
                else if (a[k] == 'i')
                    ignore_case = true;
            }
            continue;
        }
        if (nfiles < 2)
            files[nfiles++] = a;
    }
    FILE *in = (nfiles >= 1 && strcmp(files[0], "-") != 0) ? fopen(files[0], "r") : stdin;
    if (!in)
    {
        cmd__err_errno("uniq", errno, "'%s'", files[0]);
        return 1;
    }
    FILE *out = (nfiles >= 2 && strcmp(files[1], "-") != 0) ? fopen(files[1], "w") : stdout;
    if (!out)
    {
        cmd__err_errno("uniq", errno, "'%s'", files[1]);
        if (in != stdin)
            fclose(in);
        return 1;
    }
    char *prev = NULL;
    char *cur = NULL;
    size_t cap = 0;
    u64 cnt = 0;
    while (getline(&cur, &cap, in) >= 0)
    {
        if (!prev)
        {
            prev = strdup(cur);
            cnt = 1;
        }
        else if (lines_eq(prev, cur, ignore_case))
        {
            cnt++;
        }
        else
        {
            emit_line(out, prev, cnt, show_cnt, only_dup, only_uniq);
            free(prev);
            prev = strdup(cur);
            cnt = 1;
        }
    }
    if (prev)
    {
        emit_line(out, prev, cnt, show_cnt, only_dup, only_uniq);
        free(prev);
    }
    free(cur);
    if (in != stdin)
        fclose(in);
    if (out != stdout)
        fclose(out);
    return 0;
}

// end