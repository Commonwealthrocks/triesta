// diff.c
// last updated: 30/11/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include "cmd_common.h"
static bool opt_brief__ = false;
static bool opt_unified__ = false;
static bool opt_icase__ = false;
static bool opt_ign_space__ = false;
static bool opt_recursive__ = false;
static bool opt_new_file__ = false;
static int opt_ctx__ = 3;
static bool line_eq(const char *a, const char *b)
{
    if (!opt_icase__ && !opt_ign_space__)
        return strcmp(a, b) == 0;
    while (*a || *b)
    {
        if (opt_ign_space__)
        {
            while (*a == ' ' || *a == '\t')
                a++;
            while (*b == ' ' || *b == '\t')
                b++;
        }
        unsigned char ca = opt_icase__ ? (unsigned char)tolower((unsigned char)*a) : (unsigned char)*a;
        unsigned char cb = opt_icase__ ? (unsigned char)tolower((unsigned char)*b) : (unsigned char)*b;
        if (ca != cb)
            return false;
        if (*a)
            a++;
        if (*b)
            b++;
    }
    return true;
}
static char **load_file_lines(const char *path, int *out_cnt)
{
    *out_cnt = 0;
    FILE *fp = (strcmp(path, "-") == 0) ? stdin : fopen(path, "r");
    if (!fp)
        return NULL;
    char **lines = NULL;
    int cap = 0;
    char *buf = NULL;
    size_t bcap = 0;
    ssize_t len;
    while ((len = getline(&buf, &bcap, fp)) >= 0)
    {
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
            buf[--len] = '\0';
        if (*out_cnt >= cap)
        {
            cap = (cap == 0) ? 128 : (cap * 2);
            lines = (char **)realloc(lines, (usize)cap * sizeof(char *));
        }
        lines[(*out_cnt)++] = strdup(buf);
    }
    free(buf);
    if (fp != stdin)
        fclose(fp);
    return lines ? lines : (char **)calloc(1, sizeof(char *));
}
static void free_lines(char **lines, int cnt)
{
    if (!lines)
        return;
    for (int i = 0; i < cnt; i++)
        free(lines[i]);
    free(lines);
}
static int diff_files(const char *p1, const char *p2)
{
    int n1 = 0, n2 = 0;
    char **a = load_file_lines(p1, &n1);
    char **b = load_file_lines(p2, &n2);
    if (!a || !b)
    {
        if (!a && !opt_new_file__)
            cmd__err_errno("diff", errno, "'%s'", p1);
        if (!b && !opt_new_file__)
            cmd__err_errno("diff", errno, "'%s'", p2);
        free_lines(a, n1);
        free_lines(b, n2);
        return 2;
    }
    bool same = (n1 == n2);
    for (int i = 0; same && i < n1; i++)
    {
        if (!line_eq(a[i], b[i]))
            same = false;
    }
    if (same)
    {
        free_lines(a, n1);
        free_lines(b, n2);
        return 0;
    }
    if (opt_brief__)
    {
        printf("Files %s and %s differ\n", p1, p2);
        free_lines(a, n1);
        free_lines(b, n2);
        return 1;
    }
    // simple greedy/windowed diff with unified or normal output
    if (opt_unified__)
    {
        printf("--- %s\n+++ %s\n", p1, p2);
        printf("@@ -1,%d +1,%d @@\n", n1, n2);
    }
    int i = 0, j = 0;
    while (i < n1 || j < n2)
    {
        if (i < n1 && j < n2 && line_eq(a[i], b[j]))
        {
            if (opt_unified__)
                printf(" %s\n", a[i]);
            i++;
            j++;
            continue;
        }
        int best_i = -1, best_j = -1;
        for (int dist = 1; dist <= 64 && best_i < 0; dist++)
        {
            for (int di = 0; di <= dist; di++)
            {
                int dj = dist - di;
                if (i + di < n1 && j + dj < n2 && line_eq(a[i + di], b[j + dj]))
                {
                    best_i = i + di;
                    best_j = j + dj;
                    break;
                }
            }
        }
        int ei = (best_i >= 0) ? best_i : n1;
        int ej = (best_j >= 0) ? best_j : n2;
        if (opt_unified__)
        {
            for (int k = i; k < ei; k++)
                printf("-%s\n", a[k]);
            for (int k = j; k < ej; k++)
                printf("+%s\n", b[k]);
        }
        else
        {
            if (i < ei && j < ej)
                printf("%d,%dc%d,%d\n", i + 1, ei, j + 1, ej);
            else if (i < ei)
                printf("%d,%dd%d\n", i + 1, ei, j);
            else
                printf("%da%d,%d\n", i, j + 1, ej);
            for (int k = i; k < ei; k++)
                printf("< %s\n", a[k]);
            if (i < ei && j < ej)
                printf("---\n");
            for (int k = j; k < ej; k++)
                printf("> %s\n", b[k]);
        }
        i = ei;
        j = ej;
    }
    free_lines(a, n1);
    free_lines(b, n2);
    return 1;
}
static struct cmd_dir_guard diff_guard__;
static int diff_dirs(const char *d1, const char *d2)
{
    if (cmd__is_drives_root_dir(d1) || cmd__is_drives_root_dir(d2))
        return 0;
    if (!cmd__walk_enter(&diff_guard__, d1, diff_guard__.depth_ == 0))
        return 0;
    struct tin_dirent *e1 = (struct tin_dirent *)malloc(1024 * sizeof(*e1));
    struct tin_dirent *e2 = (struct tin_dirent *)malloc(1024 * sizeof(*e2));
    if (!e1 || !e2)
    {
        free(e1);
        free(e2);
        cmd__walk_leave(&diff_guard__);
        return 2;
    }
    int c1 = triesta_readdir(d1, e1, 1024);
    int c2 = triesta_readdir(d2, e2, 1024);
    int rc = 0;
    for (int i = 0; i < c1; i++)
    {
        if (strcmp(e1[i].name, ".") == 0 || strcmp(e1[i].name, "..") == 0)
            continue;
        bool found = false;
        for (int j = 0; j < c2; j++)
        {
            if (strcmp(e1[i].name, e2[j].name) == 0)
            {
                found = true;
                char p1[1024], p2[1024];
                cmd__join_path(p1, sizeof(p1), d1, e1[i].name);
                cmd__join_path(p2, sizeof(p2), d2, e2[j].name);
                int r = (e1[i].is_dir && e2[j].is_dir) ? (opt_recursive__ ? diff_dirs(p1, p2) : 0) : diff_files(p1, p2);
                if (r > rc)
                    rc = r;
                break;
            }
        }
        if (!found)
        {
            printf("Only in %s: %s\n", d1, e1[i].name);
            if (rc == 0)
                rc = 1;
        }
    }
    for (int j = 0; j < c2; j++)
    {
        if (strcmp(e2[j].name, ".") == 0 || strcmp(e2[j].name, "..") == 0)
            continue;
        bool found = false;
        for (int i = 0; i < c1; i++)
        {
            if (strcmp(e1[i].name, e2[j].name) == 0)
            {
                found = true;
                break;
            }
        }
        if (!found)
        {
            printf("Only in %s: %s\n", d2, e2[j].name);
            if (rc == 0)
                rc = 1;
        }
    }
    free(e1);
    free(e2);
    cmd__walk_leave(&diff_guard__);
    return rc;
}
int main(int argc, char **argv)
{
    const char *files[2] = {NULL, NULL};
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
            static const char *const usage[] = {"diff [-u] [-q] [-r] [-i] [-b|-w] [-N] <file1> <file2>"};
            static const struct cmd_opt_doc opts[] = {
                {"-u, -U <N>", "output unified diff"},
                {"-q", "report only when files differ"},
                {"-r", "recursively compare subdirectories"},
                {"-i", "ignore case differences"},
                {"-b, -w", "ignore whitespace differences"}};
            static const struct cmd_help_spec spec = {"diff", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'u')
                    opt_unified__ = true;
                else if (a[k] == 'q')
                    opt_brief__ = true;
                else if (a[k] == 'i')
                    opt_icase__ = true;
                else if (a[k] == 'b' || a[k] == 'w')
                    opt_ign_space__ = true;
                else if (a[k] == 'r')
                    opt_recursive__ = true;
                else if (a[k] == 'N')
                    opt_new_file__ = true;
                else if (a[k] == 'U')
                {
                    opt_unified__ = true;
                    const char *v = a[k + 1] ? (a + k + 1) : ((i + 1 < argc) ? argv[++i] : NULL);
                    if (v)
                        opt_ctx__ = atoi(v);
                    break;
                }
            }
            continue;
        }
        if (nfiles < 2)
            files[nfiles++] = a;
    }
    (void)opt_ctx__;
    if (nfiles < 2)
    {
        cmd__usage_err("diff", "missing file operands");
        return 2;
    }
    struct stat s1, s2;
    if (stat(files[0], &s1) == 0 && stat(files[1], &s2) == 0 &&
        (s1.is_dir || S_ISDIR(s1.st_mode)) && (s2.is_dir || S_ISDIR(s2.st_mode)))
        return diff_dirs(files[0], files[1]);
    return diff_files(files[0], files[1]);
}

// end