// find.c
// last updated: 27/12/2026
#include <ctype.h>
#include <errno.h>
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
enum find_op_kind
{
    FOP_NAME = 1,
    FOP_INAME,
    FOP_PATH,
    FOP_TYPE,
    FOP_EMPTY,
    FOP_PRINT,
    FOP_PRINT0,
    FOP_DELETE,
    FOP_PRUNE,
    FOP_EXEC,
    FOP_NOT,
    FOP_AND,
    FOP_OR,
    FOP_LPAREN,
    FOP_RPAREN
};
struct find_tok
{
    enum find_op_kind kind_;
    const char *arg_;
    char **exec_argv_;
    int exec_argc_;
};
static struct find_tok *toks__ = NULL;
static int ntoks__ = 0;
static int max_depth__ = 1024;
static int min_depth__ = 0;
static bool has_action__ = false;
static bool is_depth_first__ = false;
static int eval_idx__ = 0;
static bool pruned_cur__ = false;
static int find_err__ = 0;
static const char *path_base(const char *p)
{
    const char *sep = strrchr(p, '/');
    return sep ? (sep + 1) : p;
}
static bool match_ci(const char *pat, const char *str)
{
    char lp[PATH_MAX];
    char ls[PATH_MAX];
    usize i = 0;
    for (; pat[i] && i + 1 < sizeof(lp); i++)
        lp[i] = (char)tolower((unsigned char)pat[i]);
    lp[i] = '\0';
    for (i = 0; str[i] && i + 1 < sizeof(ls); i++)
        ls[i] = (char)tolower((unsigned char)str[i]);
    ls[i] = '\0';
    return fnmatch(lp, ls, 0) == 0;
}
static char *expand_exec_arg(const char *tmpl, const char *path, bool *out_owned)
{
    *out_owned = false;
    const char *hit = strstr(tmpl, "{}");
    if (!hit)
        return (char *)tmpl;
    if (strcmp(tmpl, "{}") == 0)
        return (char *)path;
    usize plen = strlen(path);
    usize count = 0;
    const char *p = tmpl;
    while ((p = strstr(p, "{}")) != NULL)
    {
        count++;
        p += 2;
    }
    usize out_len = strlen(tmpl) - (count * 2U) + (count * plen);
    char *buf = (char *)malloc(out_len + 1U);
    if (!buf)
        return (char *)tmpl;
    char *dst = buf;
    p = tmpl;
    while (*p)
    {
        if (p[0] == '{' && p[1] == '}')
        {
            memcpy(dst, path, plen);
            dst += plen;
            p += 2;
        }
        else
            *dst++ = *p++;
    }
    *dst = '\0';
    *out_owned = true;
    return buf;
}
static int run_exec(char **tmpl, int targc, const char *path)
{
    char **argv = (char **)malloc((usize)(targc + 1) * sizeof(char *));
    bool *owned = (bool *)calloc((usize)(targc > 0 ? targc : 1), sizeof(bool));
    if (!argv || !owned)
    {
        free(argv);
        free(owned);
        return 1;
    }
    for (int i = 0; i < targc; i++)
        argv[i] = expand_exec_arg(tmpl[i], path, &owned[i]);
    argv[targc] = NULL;
    int pid = fork();
    if (pid == 0)
    {
        execvp(argv[0], argv);
        _exit(127);
    }
    for (int i = 0; i < targc; i++)
    {
        if (owned[i])
            free(argv[i]);
    }
    free(owned);
    free(argv);
    if (pid < 0)
        return 1;
    int st = 0;
    waitpid(pid, &st, 0);
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : 1;
}
static bool eval_or(const char *path, const struct stat *st);
static bool eval_primary(const char *path, const struct stat *st)
{
    if (eval_idx__ >= ntoks__)
        return true;
    struct find_tok *t = &toks__[eval_idx__++];
    if (t->kind_ == FOP_NOT)
        return !eval_primary(path, st);
    if (t->kind_ == FOP_LPAREN)
    {
        bool v = eval_or(path, st);
        if (eval_idx__ < ntoks__ && toks__[eval_idx__].kind_ == FOP_RPAREN)
            eval_idx__++;
        return v;
    }
    if (t->kind_ == FOP_NAME)
        return fnmatch(t->arg_, path_base(path), 0) == 0;
    if (t->kind_ == FOP_INAME)
        return match_ci(t->arg_, path_base(path));
    if (t->kind_ == FOP_PATH)
        return fnmatch(t->arg_, path, 0) == 0;
    if (t->kind_ == FOP_TYPE)
    {
        char tc = t->arg_[0];
        if (tc == 'd')
            return st->is_dir || S_ISDIR(st->st_mode);
        if (tc == 'f')
            return !st->is_dir && !S_ISDIR(st->st_mode) && !S_ISLNK(st->st_mode);
        if (tc == 'l')
            return S_ISLNK(st->st_mode);
        return false;
    }
    if (t->kind_ == FOP_EMPTY)
    {
        if (st->is_dir || S_ISDIR(st->st_mode))
        {
            struct tin_dirent ents[4];
            int c = triesta_readdir(path, ents, 4);
            if (c < 0)
            {
                cmd__err_errno_line("find", errno, "cannot read directory '%s'", path);
                find_err__ = 1;
                return false;
            }
            int real = 0;
            for (int i = 0; i < c; i++)
            {
                if (strcmp(ents[i].name, ".") != 0 && strcmp(ents[i].name, "..") != 0)
                    real++;
            }
            return real == 0;
        }
        return st->st_size == 0;
    }
    if (t->kind_ == FOP_PRINT)
    {
        printf("%s\n", path);
        return true;
    }
    if (t->kind_ == FOP_PRINT0)
    {
        fputs(path, stdout);
        putchar('\0');
        return true;
    }
    if (t->kind_ == FOP_PRUNE)
    {
        pruned_cur__ = true;
        return true;
    }
    if (t->kind_ == FOP_DELETE)
    {
        int dres = (st->is_dir || S_ISDIR(st->st_mode)) ? rmdir(path) : unlink(path);
        if (dres != 0)
        {
            cmd__err_errno_line("find", errno, "cannot delete '%s'", path);
            find_err__ = 1;
            return false;
        }
        return true;
    }
    if (t->kind_ == FOP_EXEC)
        return run_exec(t->exec_argv_, t->exec_argc_, path) == 0;
    return true;
}
static bool eval_and(const char *path, const struct stat *st)
{
    bool v = eval_primary(path, st);
    while (eval_idx__ < ntoks__)
    {
        enum find_op_kind k = toks__[eval_idx__].kind_;
        if (k == FOP_OR || k == FOP_RPAREN)
            break;
        if (k == FOP_AND)
            eval_idx__++;
        if (!v)
        {
            // skip RHS without executing side-effect actions
            int depth = 0;
            while (eval_idx__ < ntoks__)
            {
                enum find_op_kind sk = toks__[eval_idx__].kind_;
                if (sk == FOP_LPAREN)
                    depth++;
                else if (sk == FOP_RPAREN)
                {
                    if (depth == 0)
                        break;
                    depth--;
                }
                else if (depth == 0 && sk == FOP_OR)
                    break;
                eval_idx__++;
            }
            return false;
        }
        v = eval_primary(path, st);
    }
    return v;
}
static bool eval_or(const char *path, const struct stat *st)
{
    bool v = eval_and(path, st);
    while (eval_idx__ < ntoks__ && toks__[eval_idx__].kind_ == FOP_OR)
    {
        eval_idx__++;
        if (v)
        {
            int depth = 0;
            while (eval_idx__ < ntoks__)
            {
                enum find_op_kind sk = toks__[eval_idx__].kind_;
                if (sk == FOP_LPAREN)
                    depth++;
                else if (sk == FOP_RPAREN)
                {
                    if (depth == 0)
                        break;
                    depth--;
                }
                eval_idx__++;
            }
            return true;
        }
        v = eval_and(path, st);
    }
    return v;
}
static struct cmd_dir_guard find_guard__;
static void walk_find(const char *path, int depth)
{
    struct stat st;
    if (lstat(path, &st) != 0)
    {
        cmd__err_errno("find", errno, "'%s'", path);
        find_err__ = 1;
        return;
    }
    pruned_cur__ = false;
    if (!is_depth_first__ && depth >= min_depth__)
    {
        eval_idx__ = 0;
        bool matched = (ntoks__ == 0) ? true : eval_or(path, &st);
        if (matched && !has_action__)
            printf("%s\n", path);
    }
    if (!pruned_cur__ && depth < max_depth__ && (st.is_dir || S_ISDIR(st.st_mode)) && !S_ISLNK(st.st_mode) && !cmd__is_drives_root_dir(path) && cmd__walk_enter(&find_guard__, path, depth == 0))
    {
        int count = 0;
        struct tin_dirent *entries = cmd__alloc_readdir("find", path, 1024, &count, &find_err__);
        if (entries)
        {
            for (int i = 0; i < count; i++)
            {
                if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0)
                    continue;
                char child[PATH_MAX];
                cmd__join_path(child, sizeof(child), path, entries[i].name);
                walk_find(child, depth + 1);
            }
            free(entries);
        }
        cmd__walk_leave(&find_guard__);
    }
    if (is_depth_first__ && depth >= min_depth__)
    {
        eval_idx__ = 0;
        bool matched = (ntoks__ == 0) ? true : eval_or(path, &st);
        if (matched && !has_action__)
            printf("%s\n", path);
    }
}
int main(int argc, char **argv)
{
    usize arg_cap = (usize)(argc > 1 ? argc : 1);
    const char **roots = (const char **)malloc(sizeof(char *) * arg_cap);
    toks__ = (struct find_tok *)malloc(sizeof(struct find_tok) * (arg_cap + 1));
    if (!roots || !toks__)
    {
        free(roots);
        free(toks__);
        return 1;
    }
    int nroots = 0;
    int i = 1;
    while (i < argc)
    {
        const char *a = argv[i];
        if (is_help_flag(a))
        {
            static const char *const usage[] = {"find [path...] [expression]"};
            static const struct cmd_opt_doc opts[] = {
                {"-name / -iname <pat>", "match basename (case-sensitive / insensitive)"},
                {"-path <pat>", "match full path"},
                {"-type <f|d|l>", "match file type"},
                {"-maxdepth / -mindepth <N>", "limit traversal depth"},
                {"-print / -print0 / -delete", "output or delete matched entries"},
                {"-exec <cmd> {} ;", "execute command for each match"}};
            static const struct cmd_help_spec spec = {"find", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            free(roots);
            free(toks__);
            return 0;
        }
        if (a[0] == '-' || strcmp(a, "!") == 0 || strcmp(a, "(") == 0)
            break;
        roots[nroots++] = a;
        i++;
    }
    if (nroots == 0)
        roots[nroots++] = ".";
    while (i < argc)
    {
        const char *a = argv[i++];
        if (strcmp(a, "-maxdepth") == 0 && i < argc)
            max_depth__ = atoi(argv[i++]);
        else if (strcmp(a, "-mindepth") == 0 && i < argc)
            min_depth__ = atoi(argv[i++]);
        else if (strcmp(a, "-name") == 0 && i < argc)
            toks__[ntoks__++] = (struct find_tok){FOP_NAME, argv[i++], NULL, 0};
        else if (strcmp(a, "-iname") == 0 && i < argc)
            toks__[ntoks__++] = (struct find_tok){FOP_INAME, argv[i++], NULL, 0};
        else if ((strcmp(a, "-path") == 0 || strcmp(a, "-wholename") == 0) && i < argc)
            toks__[ntoks__++] = (struct find_tok){FOP_PATH, argv[i++], NULL, 0};
        else if (strcmp(a, "-type") == 0 && i < argc)
            toks__[ntoks__++] = (struct find_tok){FOP_TYPE, argv[i++], NULL, 0};
        else if (strcmp(a, "-empty") == 0)
            toks__[ntoks__++] = (struct find_tok){FOP_EMPTY, NULL, NULL, 0};
        else if (strcmp(a, "-print") == 0)
        {
            has_action__ = true;
            toks__[ntoks__++] = (struct find_tok){FOP_PRINT, NULL, NULL, 0};
        }
        else if (strcmp(a, "-print0") == 0)
        {
            has_action__ = true;
            toks__[ntoks__++] = (struct find_tok){FOP_PRINT0, NULL, NULL, 0};
        }
        else if (strcmp(a, "-depth") == 0)
            is_depth_first__ = true;
        else if (strcmp(a, "-delete") == 0)
        {
            has_action__ = true;
            is_depth_first__ = true;
            toks__[ntoks__++] = (struct find_tok){FOP_DELETE, NULL, NULL, 0};
        }
        else if (strcmp(a, "-prune") == 0)
            toks__[ntoks__++] = (struct find_tok){FOP_PRUNE, NULL, NULL, 0};
        else if (strcmp(a, "-not") == 0 || strcmp(a, "!") == 0)
            toks__[ntoks__++] = (struct find_tok){FOP_NOT, NULL, NULL, 0};
        else if (strcmp(a, "-a") == 0 || strcmp(a, "-and") == 0)
            toks__[ntoks__++] = (struct find_tok){FOP_AND, NULL, NULL, 0};
        else if (strcmp(a, "-o") == 0 || strcmp(a, "-or") == 0)
            toks__[ntoks__++] = (struct find_tok){FOP_OR, NULL, NULL, 0};
        else if (strcmp(a, "(") == 0)
            toks__[ntoks__++] = (struct find_tok){FOP_LPAREN, NULL, NULL, 0};
        else if (strcmp(a, ")") == 0)
            toks__[ntoks__++] = (struct find_tok){FOP_RPAREN, NULL, NULL, 0};
        else if (strcmp(a, "-exec") == 0)
        {
            int start = i;
            while (i < argc && strcmp(argv[i], ";") != 0 && strcmp(argv[i], "+") != 0)
                i++;
            has_action__ = true;
            toks__[ntoks__++] = (struct find_tok){FOP_EXEC, NULL, argv + start, i - start};
            if (i < argc)
                i++;
        }
    }
    cmd__walk_init(&find_guard__);
    for (int r = 0; r < nroots; r++)
        walk_find(roots[r], 0);
    return find_err__;
}

// end