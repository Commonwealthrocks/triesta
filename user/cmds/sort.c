// sort.c
// last updated: 26/12/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include "cmd_common.h"
static bool opt_reverse__ = false;
static bool opt_numeric__ = false;
static bool opt_fold__ = false;
static bool opt_unique__ = false;
static char opt_sep__ = 0;
static int opt_key_field__ = 0;
static const char *extract_key(const char *s, int field, char sep, char *buf, usize cap)
{
    if (field <= 0)
        return s;
    const char *p = s;
    int cur = 1;
    if (sep == 0)
    {
        while (cur < field)
        {
            while (*p == ' ' || *p == '\t')
                p++;
            while (*p && *p != ' ' && *p != '\t')
                p++;
            cur++;
        }
        while (*p == ' ' || *p == '\t')
            p++;
        const char *e = p;
        while (*e && *e != ' ' && *e != '\t')
            e++;
        usize n = (usize)(e - p);
        if (n >= cap)
            n = cap - 1;
        memcpy(buf, p, n);
        buf[n] = '\0';
        return buf;
    }
    while (cur < field && *p)
    {
        const char *q = strchr(p, sep);
        if (!q)
            return "";
        p = q + 1;
        cur++;
    }
    const char *e = strchr(p, sep);
    usize n = e ? (usize)(e - p) : strlen(p);
    if (n >= cap)
        n = cap - 1;
    memcpy(buf, p, n);
    buf[n] = '\0';
    return buf;
}
static int cmp_str_mode(const char *a, const char *b)
{
    if (opt_numeric__)
    {
        double da = strtod(a, NULL);
        double db = strtod(b, NULL);
        if (da < db)
            return -1;
        if (da > db)
            return 1;
        return 0;
    }
    if (opt_fold__)
    {
        while (*a && *b)
        {
            int ca = tolower((unsigned char)*a);
            int cb = tolower((unsigned char)*b);
            if (ca != cb)
                return ca - cb;
            a++;
            b++;
        }
        return tolower((unsigned char)*a) - tolower((unsigned char)*b);
    }
    return strcmp(a, b);
}
static int sort_cmp(const void *pa, const void *pb)
{
    const char *sa = *(const char *const *)pa;
    const char *sb = *(const char *const *)pb;
    char ka[4096];
    char kb[4096];
    const char *a = extract_key(sa, opt_key_field__, opt_sep__, ka, sizeof(ka));
    const char *b = extract_key(sb, opt_key_field__, opt_sep__, kb, sizeof(kb));
    int r = cmp_str_mode(a, b);
    if (r == 0 && opt_key_field__ > 0)
        r = strcmp(sa, sb);
    return opt_reverse__ ? -r : r;
}
static void read_lines(FILE *fp, char ***io_lines, usize *io_cnt, usize *io_cap)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    while ((len = getline(&line, &cap, fp)) >= 0)
    {
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (*io_cnt >= *io_cap)
        {
            usize ncap = (*io_cap == 0) ? 256 : (*io_cap * 2);
            char **nl = (char **)realloc(*io_lines, ncap * sizeof(char *));
            if (!nl)
                break;
            *io_lines = nl;
            *io_cap = ncap;
        }
        (*io_lines)[(*io_cnt)++] = strdup(line);
    }
    free(line);
}
int main(int argc, char **argv)
{
    const char *out_path = NULL;
    const char **files = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!files)
        return 2;
    int nfiles = 0;
    bool end_opts = false;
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
            static const char *const usage[] = {"sort [-r] [-n] [-u] [-f] [-k field] [-t sep] [-o out] [file...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-r", "reverse comparison order"},
                {"-n", "compare according to numeric value"},
                {"-u", "output only unique lines"},
                {"-f", "fold lower case to upper case"},
                {"-k <n>", "sort via key field n (1-based)"},
                {"-t <sep>", "use sep as field separator"},
                {"-o <file>", "write result to file"}};
            static const struct cmd_help_spec spec = {"sort", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'r')
                    opt_reverse__ = true;
                else if (a[k] == 'n')
                    opt_numeric__ = true;
                else if (a[k] == 'u')
                    opt_unique__ = true;
                else if (a[k] == 'f')
                    opt_fold__ = true;
                else if (a[k] == 't')
                {
                    const char *ts = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (ts)
                        opt_sep__ = ts[0];
                    break;
                }
                else if (a[k] == 'k')
                {
                    const char *ks = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (ks)
                        opt_key_field__ = atoi(ks);
                    break;
                }
                else if (a[k] == 'o')
                {
                    out_path = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    break;
                }
            }
            continue;
        }
        files[nfiles++] = a;
    }
    char **lines = NULL;
    usize cnt = 0;
    usize cap = 0;
    if (nfiles == 0)
    {
        read_lines(stdin, &lines, &cnt, &cap);
    }
    else
    {
        for (int i = 0; i < nfiles; i++)
        {
            FILE *fp = (strcmp(files[i], "-") == 0) ? stdin : fopen(files[i], "r");
            if (!fp)
            {
                cmd__err_errno("sort", errno, "'%s'", files[i]);
                return 2;
            }
            read_lines(fp, &lines, &cnt, &cap);
            if (fp != stdin)
                fclose(fp);
        }
    }
    if (cnt > 1)
        qsort(lines, cnt, sizeof(char *), sort_cmp);
    FILE *out = out_path ? fopen(out_path, "w") : stdout;
    if (!out)
    {
        cmd__err_errno("sort", errno, "'%s'", out_path);
        return 2;
    }
    for (usize i = 0; i < cnt; i++)
    {
        if (opt_unique__ && i > 0 && sort_cmp(&lines[i - 1], &lines[i]) == 0)
            continue;
        fprintf(out, "%s\n", lines[i]);
    }
    if (out != stdout)
        fclose(out);
    for (usize i = 0; i < cnt; i++)
        free(lines[i]);
    free(lines);
    return 0;
}

// end