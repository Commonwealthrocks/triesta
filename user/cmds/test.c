// test.c
// last updated: 29/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static char **t_argv__ = NULL;
static int t_argc__ = 0;
static int t_pos__ = 0;
static bool parse_or(void);
static bool eval_unary(const char *op, const char *arg)
{
    if (strcmp(op, "-z") == 0)
        return arg[0] == '\0';
    if (strcmp(op, "-n") == 0)
        return arg[0] != '\0';
    if (strcmp(op, "-t") == 0)
        return isatty(atoi(arg)) != 0;
    if (strcmp(op, "-L") == 0 || strcmp(op, "-h") == 0)
    {
        struct stat st;
        return lstat(arg, &st) == 0 && S_ISLNK(st.st_mode);
    }
    struct stat st;
    if (stat(arg, &st) != 0)
        return false;
    if (strcmp(op, "-e") == 0)
        return true;
    if (strcmp(op, "-f") == 0)
        return S_ISREG(st.st_mode) || (!st.is_dir && !S_ISDIR(st.st_mode));
    if (strcmp(op, "-d") == 0)
        return st.is_dir || S_ISDIR(st.st_mode);
    if (strcmp(op, "-s") == 0)
        return st.st_size > 0;
    if (strcmp(op, "-r") == 0)
        return access(arg, R_OK) == 0;
    if (strcmp(op, "-w") == 0)
        return access(arg, W_OK) == 0;
    if (strcmp(op, "-x") == 0)
        return access(arg, X_OK) == 0;
    if (strcmp(op, "-b") == 0)
        return S_ISBLK(st.st_mode);
    if (strcmp(op, "-c") == 0)
        return S_ISCHR(st.st_mode);
    if (strcmp(op, "-p") == 0)
        return S_ISFIFO(st.st_mode);
    if (strcmp(op, "-S") == 0)
        return S_ISSOCK(st.st_mode);
    if (strcmp(op, "-u") == 0)
        return (st.st_mode & 04000) != 0;
    if (strcmp(op, "-g") == 0)
        return (st.st_mode & 02000) != 0;
    if (strcmp(op, "-k") == 0)
        return (st.st_mode & 01000) != 0;
    return false;
}
static bool is_unary_op(const char *s)
{
    if (!s || s[0] != '-' || s[1] == '\0' || s[2] != '\0')
        return false;
    return strchr("znLhefdsrwxbcpsuBgkt", s[1]) != NULL || s[1] == 'S';
}
static bool is_binary_op(const char *s)
{
    return strcmp(s, "=") == 0 || strcmp(s, "==") == 0 || strcmp(s, "!=") == 0 ||
           strcmp(s, "<") == 0 || strcmp(s, ">") == 0 ||
           strcmp(s, "-eq") == 0 || strcmp(s, "-ne") == 0 ||
           strcmp(s, "-lt") == 0 || strcmp(s, "-le") == 0 ||
           strcmp(s, "-gt") == 0 || strcmp(s, "-ge") == 0 ||
           strcmp(s, "-nt") == 0 || strcmp(s, "-ot") == 0 || strcmp(s, "-ef") == 0;
}
static bool eval_binary(const char *l, const char *op, const char *r)
{
    if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0)
        return strcmp(l, r) == 0;
    if (strcmp(op, "!=") == 0)
        return strcmp(l, r) != 0;
    if (strcmp(op, "<") == 0)
        return strcmp(l, r) < 0;
    if (strcmp(op, ">") == 0)
        return strcmp(l, r) > 0;
    if (strcmp(op, "-nt") == 0 || strcmp(op, "-ot") == 0 || strcmp(op, "-ef") == 0)
    {
        struct stat s1, s2;
        int r1 = stat(l, &s1);
        int r2 = stat(r, &s2);
        if (strcmp(op, "-ef") == 0)
            return r1 == 0 && r2 == 0 && s1.st_dev == s2.st_dev && s1.st_ino == s2.st_ino;
        if (strcmp(op, "-nt") == 0)
            return r1 == 0 && (r2 != 0 || s1.st_mtime > s2.st_mtime);
        return r2 == 0 && (r1 != 0 || s1.st_mtime < s2.st_mtime);
    }
    i64 a = (i64)strtoll(l, NULL, 10);
    i64 b = (i64)strtoll(r, NULL, 10);
    if (strcmp(op, "-eq") == 0)
        return a == b;
    if (strcmp(op, "-ne") == 0)
        return a != b;
    if (strcmp(op, "-lt") == 0)
        return a < b;
    if (strcmp(op, "-le") == 0)
        return a <= b;
    if (strcmp(op, "-gt") == 0)
        return a > b;
    if (strcmp(op, "-ge") == 0)
        return a >= b;
    return false;
}
static bool parse_primary(void)
{
    if (t_pos__ >= t_argc__)
        return false;
    const char *tok = t_argv__[t_pos__];
    if (strcmp(tok, "!") == 0)
    {
        t_pos__++;
        return !parse_primary();
    }
    if (strcmp(tok, "(") == 0)
    {
        t_pos__++;
        bool v = parse_or();
        if (t_pos__ < t_argc__ && strcmp(t_argv__[t_pos__], ")") == 0)
            t_pos__++;
        return v;
    }
    if (t_pos__ + 2 < t_argc__ && is_binary_op(t_argv__[t_pos__ + 1]))
    {
        const char *l = t_argv__[t_pos__];
        const char *op = t_argv__[t_pos__ + 1];
        const char *r = t_argv__[t_pos__ + 2];
        t_pos__ += 3;
        return eval_binary(l, op, r);
    }
    if (t_pos__ + 1 < t_argc__ && is_unary_op(tok))
    {
        const char *arg = t_argv__[t_pos__ + 1];
        t_pos__ += 2;
        return eval_unary(tok, arg);
    }
    t_pos__++;
    return tok[0] != '\0';
}
static bool parse_and(void)
{
    bool v = parse_primary();
    while (t_pos__ < t_argc__ && strcmp(t_argv__[t_pos__], "-a") == 0)
    {
        t_pos__++;
        bool r = parse_primary();
        v = v && r;
    }
    return v;
}
static bool parse_or(void)
{
    bool v = parse_and();
    while (t_pos__ < t_argc__ && strcmp(t_argv__[t_pos__], "-o") == 0)
    {
        t_pos__++;
        bool r = parse_and();
        v = v || r;
    }
    return v;
}
int main(int argc, char **argv)
{
    const char *prog = argv[0];
    const char *sl = strrchr(prog, '/');
    if (sl)
        prog = sl + 1;
    int end = argc;
    if (strcmp(prog, "[") == 0)
    {
        if (argc < 2 || strcmp(argv[argc - 1], "]") != 0)
        {
            fprintf(stderr, "[: missing ']'\n");
            return 2;
        }
        end = argc - 1;
    }
    t_argv__ = argv + 1;
    t_argc__ = end - 1;
    t_pos__ = 0;
    if (t_argc__ == 0)
        return 1;
    return parse_or() ? 0 : 1;
}

// end