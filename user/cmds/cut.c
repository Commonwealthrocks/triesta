// cut.c
// last updated: 26/12/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include "cmd_common.h"
#define CUT_MAX_RANGES 1024
struct cut_range
{
    int lo_;
    int hi_;
};
static int parse_ranges(const char *spec, struct cut_range *out, int cap)
{
    int n = 0;
    const char *p = spec;
    while (*p && n < cap)
    {
        int lo = 1;
        int hi = 0x7FFFFFFF;
        if (*p == '-')
        {
            p++;
            hi = (*p >= '0' && *p <= '9') ? (int)strtol(p, (char **)&p, 10) : 0x7FFFFFFF;
        }
        else
        {
            lo = (int)strtol(p, (char **)&p, 10);
            if (*p == '-')
            {
                p++;
                hi = (*p >= '0' && *p <= '9') ? (int)strtol(p, (char **)&p, 10) : 0x7FFFFFFF;
            }
            else
                hi = lo;
        }
        if (lo < 1)
            lo = 1;
        out[n].lo_ = lo;
        out[n].hi_ = hi;
        n++;
        if (*p == ',')
            p++;
        else
            break;
    }
    return n;
}
static bool in_ranges(int idx, const struct cut_range *r, int nr)
{
    for (int i = 0; i < nr; i++)
    {
        if (idx >= r[i].lo_ && idx <= r[i].hi_)
            return true;
    }
    return false;
}
static void cut_stream(FILE *fp, int mode, char delim, bool only_delim, const struct cut_range *r, int nr)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    while ((len = getline(&line, &cap, fp)) >= 0)
    {
        bool had_nl = (len > 0 && line[len - 1] == '\n');
        if (had_nl)
            line[--len] = '\0';
        if (mode == 1)
        {
            for (ssize_t i = 0; i < len; i++)
            {
                if (in_ranges((int)(i + 1), r, nr))
                    putchar((unsigned char)line[i]);
            }
            if (had_nl)
                putchar('\n');
        }
        else
        {
            if (strchr(line, delim) == NULL)
            {
                if (!only_delim)
                {
                    fputs(line, stdout);
                    if (had_nl)
                        putchar('\n');
                }
                continue;
            }
            int field = 1;
            bool first = true;
            char *p = line;
            for (;;)
            {
                char *sep = strchr(p, delim);
                if (sep)
                    *sep = '\0';
                if (in_ranges(field, r, nr))
                {
                    if (!first)
                        putchar((unsigned char)delim);
                    fputs(p, stdout);
                    first = false;
                }
                if (!sep)
                    break;
                p = sep + 1;
                field++;
            }
            if (had_nl)
                putchar('\n');
        }
    }
    free(line);
}
int main(int argc, char **argv)
{
    int mode = 0;
    char delim = '\t';
    bool only_delim = false;
    bool end_opts = false;
    const char *list_spec = NULL;
    const char **files = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!files)
        return 1;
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
            static const char *const usage[] = {"cut -b|-c|-f <list> [-d delim] [-s] [file...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-b, -c <list>", "select only these bytes/characters"},
                {"-f <list>", "select only these fields"},
                {"-d <delim>", "use delim instead of TAB for field delimiter"},
                {"-s", "do not print lines not containing delimiters"}};
            static const struct cmd_help_spec spec = {"cut", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'b' || a[k] == 'c')
                {
                    mode = 1;
                    list_spec = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    break;
                }
                if (a[k] == 'f')
                {
                    mode = 2;
                    list_spec = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    break;
                }
                if (a[k] == 'd')
                {
                    const char *ds = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (ds)
                        delim = ds[0];
                    break;
                }
                if (a[k] == 's')
                    only_delim = true;
            }
            continue;
        }
        files[nfiles++] = a;
    }
    if (mode == 0 || !list_spec)
    {
        cmd__usage_err("cut", "must specify -b, -c, or -f");
        return 1;
    }
    struct cut_range ranges[CUT_MAX_RANGES];
    int nr = parse_ranges(list_spec, ranges, CUT_MAX_RANGES);
    if (nr <= 0)
    {
        cmd__err("cut", "invalid list '%s'", list_spec);
        return 1;
    }
    if (nfiles == 0)
    {
        cut_stream(stdin, mode, delim, only_delim, ranges, nr);
        return 0;
    }
    int ret = 0;
    for (int i = 0; i < nfiles; i++)
    {
        FILE *fp = (strcmp(files[i], "-") == 0) ? stdin : fopen(files[i], "r");
        if (!fp)
        {
            cmd__err_errno("cut", errno, "'%s'", files[i]);
            ret = 1;
            continue;
        }
        cut_stream(fp, mode, delim, only_delim, ranges, nr);
        if (fp != stdin)
            fclose(fp);
    }
    return ret;
}

// end