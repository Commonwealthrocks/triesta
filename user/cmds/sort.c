// sort.c
// last updated: 27/12/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include "cmd_common.h"
#define SORT_MAX_KEYS 16
struct sort_key_spec
{
    int start_field_;
    int end_field_;
    bool is_numeric_;
    bool is_reverse_;
    bool is_fold_;
    bool has_opts_;
};
static bool opt_reverse__ = false;
static bool opt_numeric__ = false;
static bool opt_fold__ = false;
static bool opt_unique__ = false;
static char opt_sep__ = 0;
static struct sort_key_spec opt_keys__[SORT_MAX_KEYS];
static int opt_nkeys__ = 0;
static void parse_key_spec(const char *ks)
{
    if (!ks || !ks[0] || opt_nkeys__ >= SORT_MAX_KEYS)
        return;
    struct sort_key_spec spec;
    memset(&spec, 0, sizeof(spec));
    const char *p = ks;
    spec.start_field_ = (int)strtol(p, (char **)&p, 10);
    if (spec.start_field_ < 1)
        return;
    if (*p == '.')
    {
        p++;
        (void)strtol(p, (char **)&p, 10);
    }
    while (*p && *p != ',')
    {
        if (*p == 'n')
        {
            spec.is_numeric_ = true;
            spec.has_opts_ = true;
        }
        else if (*p == 'r')
        {
            spec.is_reverse_ = true;
            spec.has_opts_ = true;
        }
        else if (*p == 'f')
        {
            spec.is_fold_ = true;
            spec.has_opts_ = true;
        }
        p++;
    }
    if (*p == ',')
    {
        p++;
        spec.end_field_ = (int)strtol(p, (char **)&p, 10);
        if (*p == '.')
        {
            p++;
            (void)strtol(p, (char **)&p, 10);
        }
        while (*p)
        {
            if (*p == 'n')
            {
                spec.is_numeric_ = true;
                spec.has_opts_ = true;
            }
            else if (*p == 'r')
            {
                spec.is_reverse_ = true;
                spec.has_opts_ = true;
            }
            else if (*p == 'f')
            {
                spec.is_fold_ = true;
                spec.has_opts_ = true;
            }
            p++;
        }
    }
    opt_keys__[opt_nkeys__++] = spec;
}
static const char *extract_key_range(const char *s, int start_f, int end_f, char sep, char *buf, usize cap)
{
    if (start_f <= 0)
        return s;
    const char *p = s;
    int cur = 1;
    if (sep == 0)
    {
        while (cur < start_f)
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
        if (end_f >= start_f)
        {
            while (cur <= end_f && *e)
            {
                while (*e == ' ' || *e == '\t')
                    e++;
                while (*e && *e != ' ' && *e != '\t')
                    e++;
                cur++;
            }
        }
        else
        {
            while (*e)
                e++;
        }
        usize n = (usize)(e - p);
        if (n >= cap)
            n = cap - 1;
        memcpy(buf, p, n);
        buf[n] = '\0';
        return buf;
    }
    while (cur < start_f && *p)
    {
        const char *q = strchr(p, sep);
        if (!q)
            return "";
        p = q + 1;
        cur++;
    }
    const char *e = p;
    if (end_f >= start_f)
    {
        while (cur <= end_f && *e)
        {
            const char *q = strchr(e, sep);
            if (!q)
            {
                e = e + strlen(e);
                break;
            }
            e = (cur == end_f) ? q : (q + 1);
            cur++;
        }
    }
    else
    {
        e = p + strlen(p);
    }
    usize n = (usize)(e - p);
    if (n >= cap)
        n = cap - 1;
    memcpy(buf, p, n);
    buf[n] = '\0';
    return buf;
}
static int cmp_str_mode(const char *a, const char *b, bool is_num, bool is_fold)
{
    if (is_num)
    {
        double da = strtod(a, NULL);
        double db = strtod(b, NULL);
        if (da < db)
            return -1;
        if (da > db)
            return 1;
        return 0;
    }
    if (is_fold)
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
    if (opt_nkeys__ > 0)
    {
        char ka[4096];
        char kb[4096];
        for (int k = 0; k < opt_nkeys__; k++)
        {
            const struct sort_key_spec *ks = &opt_keys__[k];
            const char *a = extract_key_range(sa, ks->start_field_, ks->end_field_, opt_sep__, ka, sizeof(ka));
            const char *b = extract_key_range(sb, ks->start_field_, ks->end_field_, opt_sep__, kb, sizeof(kb));
            bool is_num = ks->has_opts_ ? ks->is_numeric_ : opt_numeric__;
            bool is_fld = ks->has_opts_ ? ks->is_fold_ : opt_fold__;
            bool is_rev = ks->has_opts_ ? ks->is_reverse_ : opt_reverse__;
            int r = cmp_str_mode(a, b, is_num, is_fld);
            if (r != 0)
                return is_rev ? -r : r;
        }
        int r = strcmp(sa, sb);
        return opt_reverse__ ? -r : r;
    }
    int r = cmp_str_mode(sa, sb, opt_numeric__, opt_fold__);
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
            static const char *const usage[] = {"sort [-r] [-n] [-u] [-f] [-k keydef] [-t sep] [-o out] [file...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-r", "reverse comparison order"},
                {"-n", "compare according to numeric value"},
                {"-u", "output only unique lines"},
                {"-f", "fold lower case to upper case"},
                {"-k <pos1[,pos2]>", "sort via key definition (supports n, r, f modifiers)"},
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
                        parse_key_spec(ks);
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