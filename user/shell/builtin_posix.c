// builtin_posix.c
// last updated: 26/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
struct posix_test_ctx
{
    char **argv_;
    int argc_;
    int pos_;
};
static bool is_test_or_ok(struct posix_test_ctx *ctx);
static bool is_test_unary_ok(const char *op, const char *arg)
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
static bool is_test_unary_op(const char *s)
{
    if (!s || s[0] != '-' || s[1] == '\0' || s[2] != '\0')
        return false;
    return strchr("znLhefdsrwxbcpsuBgkt", s[1]) != NULL || s[1] == 'S';
}
static bool is_test_binary_op(const char *s)
{
    return strcmp(s, "=") == 0 || strcmp(s, "==") == 0 || strcmp(s, "!=") == 0 ||
           strcmp(s, "<") == 0 || strcmp(s, ">") == 0 ||
           strcmp(s, "-eq") == 0 || strcmp(s, "-ne") == 0 ||
           strcmp(s, "-lt") == 0 || strcmp(s, "-le") == 0 ||
           strcmp(s, "-gt") == 0 || strcmp(s, "-ge") == 0 ||
           strcmp(s, "-nt") == 0 || strcmp(s, "-ot") == 0 || strcmp(s, "-ef") == 0;
}
static bool is_test_binary_ok(const char *l, const char *op, const char *r)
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
static bool is_test_primary_ok(struct posix_test_ctx *ctx)
{
    if (ctx->pos_ >= ctx->argc_)
        return false;
    const char *tok = ctx->argv_[ctx->pos_];
    if (strcmp(tok, "!") == 0)
    {
        ctx->pos_++;
        return !is_test_primary_ok(ctx);
    }
    if (strcmp(tok, "(") == 0)
    {
        ctx->pos_++;
        bool is_ok = is_test_or_ok(ctx);
        if (ctx->pos_ < ctx->argc_ && strcmp(ctx->argv_[ctx->pos_], ")") == 0)
            ctx->pos_++;
        return is_ok;
    }
    if (ctx->pos_ + 2 < ctx->argc_ && is_test_binary_op(ctx->argv_[ctx->pos_ + 1]))
    {
        const char *l = ctx->argv_[ctx->pos_];
        const char *op = ctx->argv_[ctx->pos_ + 1];
        const char *r = ctx->argv_[ctx->pos_ + 2];
        ctx->pos_ += 3;
        return is_test_binary_ok(l, op, r);
    }
    if (ctx->pos_ + 1 < ctx->argc_ && is_test_unary_op(tok))
    {
        const char *arg = ctx->argv_[ctx->pos_ + 1];
        ctx->pos_ += 2;
        return is_test_unary_ok(tok, arg);
    }
    ctx->pos_++;
    return tok[0] != '\0';
}
static bool is_test_and_ok(struct posix_test_ctx *ctx)
{
    bool is_val = is_test_primary_ok(ctx);
    while (ctx->pos_ < ctx->argc_ && strcmp(ctx->argv_[ctx->pos_], "-a") == 0)
    {
        ctx->pos_++;
        bool is_rhs = is_test_primary_ok(ctx);
        is_val = is_val && is_rhs;
    }
    return is_val;
}
static bool is_test_or_ok(struct posix_test_ctx *ctx)
{
    bool is_val = is_test_and_ok(ctx);
    while (ctx->pos_ < ctx->argc_ && strcmp(ctx->argv_[ctx->pos_], "-o") == 0)
    {
        ctx->pos_++;
        bool is_rhs = is_test_and_ok(ctx);
        is_val = is_val || is_rhs;
    }
    return is_val;
}
static int builtin_run_test(int argc, char **argv, bool is_bracket)
{
    int end = argc;
    if (is_bracket)
    {
        if (argc < 2 || strcmp(argv[argc - 1], "]") != 0)
        {
            fprintf(stderr, "[: missing ']'\n");
            return 2;
        }
        end = argc - 1;
    }
    struct posix_test_ctx ctx;
    ctx.argv_ = argv + 1;
    ctx.argc_ = end - 1;
    ctx.pos_ = 0;
    if (ctx.argc_ == 0)
        return 1;
    return is_test_or_ok(&ctx) ? 0 : 1;
}
struct ext_test_tok
{
    char *raw_;
    bool is_op_;
    bool is_quoted_;
};
struct ext_test_ctx
{
    struct ext_test_tok *toks_;
    int ntoks_;
    int pos_;
    bool is_err_;
};
static bool is_ext_test_or_ok(struct ext_test_ctx *ctx);
static void ext_expand_tok(const char *raw, char *out, usize cap)
{
    if (!raw || !out || cap == 0)
        return;
    shell__expand_word(raw, out, (int)cap);
}
static bool is_ext_test_word_tok(const struct ext_test_tok *t)
{
    if (!t || t->is_op_)
        return false;
    return true;
}
static bool is_ext_test_primary_ok(struct ext_test_ctx *ctx)
{
    if (ctx->pos_ >= ctx->ntoks_)
        return false;
    struct ext_test_tok *cur = &ctx->toks_[ctx->pos_];
    if (!cur->is_quoted_ && strcmp(cur->raw_, "!") == 0)
    {
        ctx->pos_++;
        return !is_ext_test_primary_ok(ctx);
    }
    if (cur->is_op_ && strcmp(cur->raw_, "(") == 0)
    {
        ctx->pos_++;
        bool is_ok = is_ext_test_or_ok(ctx);
        if (ctx->pos_ < ctx->ntoks_ && ctx->toks_[ctx->pos_].is_op_ && strcmp(ctx->toks_[ctx->pos_].raw_, ")") == 0)
            ctx->pos_++;
        else
            ctx->is_err_ = true;
        return is_ok;
    }
    if (ctx->pos_ + 2 < ctx->ntoks_ && !ctx->toks_[ctx->pos_ + 1].is_quoted_ &&
        is_test_binary_op(ctx->toks_[ctx->pos_ + 1].raw_) && is_ext_test_word_tok(cur) &&
        is_ext_test_word_tok(&ctx->toks_[ctx->pos_ + 2]))
    {
        char *lhs = (char *)malloc(16384);
        char *rhs = (char *)malloc(16384);
        if (!lhs || !rhs)
        {
            free(lhs);
            free(rhs);
            ctx->pos_ += 3;
            return false;
        }
        const char *op = ctx->toks_[ctx->pos_ + 1].raw_;
        bool is_rhs_quoted = ctx->toks_[ctx->pos_ + 2].is_quoted_;
        ext_expand_tok(cur->raw_, lhs, 16384);
        ext_expand_tok(ctx->toks_[ctx->pos_ + 2].raw_, rhs, 16384);
        ctx->pos_ += 3;
        bool is_res = false;
        if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0)
            is_res = is_rhs_quoted ? (strcmp(lhs, rhs) == 0) : is_glob_match(rhs, lhs);
        else if (strcmp(op, "!=") == 0)
            is_res = is_rhs_quoted ? (strcmp(lhs, rhs) != 0) : !is_glob_match(rhs, lhs);
        else
            is_res = is_test_binary_ok(lhs, op, rhs);
        free(lhs);
        free(rhs);
        return is_res;
    }
    if (ctx->pos_ + 1 < ctx->ntoks_ && !cur->is_quoted_ && is_test_unary_op(cur->raw_) &&
        is_ext_test_word_tok(&ctx->toks_[ctx->pos_ + 1]))
    {
        char *arg = (char *)malloc(16384);
        if (!arg)
        {
            ctx->pos_ += 2;
            return false;
        }
        const char *op = cur->raw_;
        ext_expand_tok(ctx->toks_[ctx->pos_ + 1].raw_, arg, 16384);
        ctx->pos_ += 2;
        bool is_res = is_test_unary_ok(op, arg);
        free(arg);
        return is_res;
    }
    char *val = (char *)malloc(16384);
    if (!val)
    {
        ctx->pos_++;
        return false;
    }
    ext_expand_tok(cur->raw_, val, 16384);
    ctx->pos_++;
    bool is_nonempty = (val[0] != '\0');
    free(val);
    return is_nonempty;
}
static bool is_ext_test_and_ok(struct ext_test_ctx *ctx)
{
    bool is_val = is_ext_test_primary_ok(ctx);
    while (ctx->pos_ < ctx->ntoks_ && ctx->toks_[ctx->pos_].is_op_ && strcmp(ctx->toks_[ctx->pos_].raw_, "&&") == 0)
    {
        ctx->pos_++;
        if (is_val)
        {
            is_val = is_ext_test_primary_ok(ctx);
        }
        else
        {
            int pdepth = 0;
            while (ctx->pos_ < ctx->ntoks_)
            {
                struct ext_test_tok *t = &ctx->toks_[ctx->pos_];
                if (t->is_op_ && strcmp(t->raw_, "(") == 0)
                    pdepth++;
                else if (t->is_op_ && strcmp(t->raw_, ")") == 0)
                {
                    if (pdepth == 0)
                        break;
                    pdepth--;
                }
                else if (pdepth == 0 && t->is_op_ && (strcmp(t->raw_, "&&") == 0 || strcmp(t->raw_, "||") == 0))
                    break;
                ctx->pos_++;
            }
        }
    }
    return is_val;
}
static bool is_ext_test_or_ok(struct ext_test_ctx *ctx)
{
    bool is_val = is_ext_test_and_ok(ctx);
    while (ctx->pos_ < ctx->ntoks_ && ctx->toks_[ctx->pos_].is_op_ && strcmp(ctx->toks_[ctx->pos_].raw_, "||") == 0)
    {
        ctx->pos_++;
        if (!is_val)
        {
            is_val = is_ext_test_and_ok(ctx);
        }
        else
        {
            int pdepth = 0;
            while (ctx->pos_ < ctx->ntoks_)
            {
                struct ext_test_tok *t = &ctx->toks_[ctx->pos_];
                if (t->is_op_ && strcmp(t->raw_, "(") == 0)
                    pdepth++;
                else if (t->is_op_ && strcmp(t->raw_, ")") == 0)
                {
                    if (pdepth == 0)
                        break;
                    pdepth--;
                }
                else if (pdepth == 0 && t->is_op_ && strcmp(t->raw_, "||") == 0)
                    break;
                ctx->pos_++;
            }
        }
    }
    return is_val;
}
static bool ext_test_push_tok(struct ext_test_tok **io_toks, int *ntoks, int *io_cap, const char *s, int len, bool is_op, bool is_quoted)
{
    if (*ntoks >= *io_cap)
    {
        int ncap = (*io_cap > 0) ? (*io_cap * 2) : 64;
        struct ext_test_tok *nt = (struct ext_test_tok *)realloc(*io_toks, (usize)ncap * sizeof(*nt));
        if (!nt)
            return false;
        *io_toks = nt;
        *io_cap = ncap;
    }
    char *copy = (char *)malloc((usize)len + 1);
    if (!copy)
        return false;
    memcpy(copy, s, (usize)len);
    copy[len] = '\0';
    (*io_toks)[*ntoks].raw_ = copy;
    (*io_toks)[*ntoks].is_op_ = is_op;
    (*io_toks)[*ntoks].is_quoted_ = is_quoted;
    (*ntoks)++;
    return true;
}
int shell__exec_ext_test(const char *expr)
{
    if (!expr)
        return 1;
    struct ext_test_tok *toks = NULL;
    int ntoks = 0;
    int cap = 0;
    int i = 0;
    while (expr[i])
    {
        while (expr[i] == ' ' || expr[i] == '\t' || expr[i] == '\n' || expr[i] == '\r')
            i++;
        if (!expr[i])
            break;
        if ((expr[i] == '&' && expr[i + 1] == '&') || (expr[i] == '|' && expr[i + 1] == '|'))
        {
            ext_test_push_tok(&toks, &ntoks, &cap, expr + i, 2, true, false);
            i += 2;
            continue;
        }
        if (expr[i] == '(' || expr[i] == ')')
        {
            ext_test_push_tok(&toks, &ntoks, &cap, expr + i, 1, true, false);
            i++;
            continue;
        }
        int start = i;
        bool is_quoted = false;
        while (expr[i])
        {
            char c = expr[i];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '(' || c == ')')
                break;
            if ((c == '&' && expr[i + 1] == '&') || (c == '|' && expr[i + 1] == '|'))
                break;
            if (c == '\\' && expr[i + 1])
            {
                is_quoted = true;
                i += 2;
                continue;
            }
            if (c == '\'')
            {
                is_quoted = true;
                i++;
                while (expr[i] && expr[i] != '\'')
                    i++;
                if (expr[i])
                    i++;
                continue;
            }
            if (c == '"')
            {
                is_quoted = true;
                int e = shell__skip_double_quote(expr, i);
                i = expr[e] ? (e + 1) : e;
                continue;
            }
            if (c == '$' && expr[i + 1] == '(' && expr[i + 2] == '(')
            {
                int e = shell__find_arith_end(expr, i + 3);
                if (e >= 0)
                {
                    i = e + 2;
                    continue;
                }
            }
            if (c == '$' && expr[i + 1] == '(')
            {
                int e = shell__find_cmdsub_end(expr, i + 2);
                if (e >= 0)
                {
                    i = e + 1;
                    continue;
                }
            }
            if (c == '$' && expr[i + 1] == '{')
            {
                int e = shell__find_brace_end(expr, i + 2);
                if (e >= 0)
                {
                    i = e + 1;
                    continue;
                }
            }
            i++;
        }
        ext_test_push_tok(&toks, &ntoks, &cap, expr + start, i - start, false, is_quoted);
    }
    int rc = 1;
    if (ntoks > 0)
    {
        struct ext_test_ctx ctx;
        ctx.toks_ = toks;
        ctx.ntoks_ = ntoks;
        ctx.pos_ = 0;
        ctx.is_err_ = false;
        bool is_ok = is_ext_test_or_ok(&ctx);
        if (ctx.is_err_)
            rc = 2;
        else
            rc = is_ok ? 0 : 1;
    }
    for (int k = 0; k < ntoks; k++)
        free(toks[k].raw_);
    free(toks);
    return rc;
}
static int printf_hex_val(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}
static bool should_stop_escaped(const char *s, bool is_stop_on_c)
{
    while (*s)
    {
        if (*s != '\\' || !s[1])
        {
            putchar((u8)*s++);
            continue;
        }
        s++;
        char c = *s++;
        if (is_stop_on_c && c == 'c')
            return true;
        if (c >= '0' && c <= '7')
        {
            int val = c - '0';
            int lim = (c == '0' && is_stop_on_c) ? 3 : 2;
            for (int k = 0; k < lim && *s >= '0' && *s <= '7'; k++)
                val = (val << 3) | (*s++ - '0');
            putchar(val & 0xFF);
            continue;
        }
        if (c == 'x')
        {
            int h1 = printf_hex_val(*s);
            if (h1 >= 0)
            {
                s++;
                int h2 = printf_hex_val(*s);
                if (h2 >= 0)
                {
                    s++;
                    putchar((h1 << 4) | h2);
                }
                else
                    putchar(h1);
            }
            continue;
        }
        switch (c)
        {
        case 'n':
            putchar('\n');
            break;
        case 'r':
            putchar('\r');
            break;
        case 't':
            putchar('\t');
            break;
        case 'a':
            putchar('\a');
            break;
        case 'b':
            putchar('\b');
            break;
        case 'f':
            putchar('\f');
            break;
        case 'v':
            putchar('\v');
            break;
        case '\\':
            putchar('\\');
            break;
        case '"':
            putchar('"');
            break;
        case '\'':
            putchar('\'');
            break;
        default:
            putchar('\\');
            putchar((u8)c);
            break;
        }
    }
    return false;
}
static i64 printf_arg_i64(const char *a)
{
    if (!a || !a[0])
        return 0;
    if ((a[0] == '\'' || a[0] == '"') && a[1] != '\0')
        return (u8)a[1];
    return (i64)strtoll(a, NULL, 0);
}
static u64 printf_arg_u64(const char *a)
{
    if (!a || !a[0])
        return 0;
    if ((a[0] == '\'' || a[0] == '"') && a[1] != '\0')
        return (u8)a[1];
    return (u64)strtoull(a, NULL, 0);
}
static int builtin_run_printf(int argc, char **argv)
{
    int idx = 1;
    if (idx < argc && strcmp(argv[idx], "--") == 0)
    {
        idx++;
    }
    else if (idx < argc && is_help_flag(argv[idx]))
    {
        static const char *const usage[] = {"printf <format> [arguments...]"};
        static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"printf", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    if (idx >= argc)
    {
        cmd__usage_err("printf", "missing format operand");
        return 1;
    }
    const char *fmt = argv[idx++];
    int argi = idx;
    for (;;)
    {
        int start_argi = argi;
        for (const char *p = fmt; *p; p++)
        {
            if (*p == '\\' && p[1])
            {
                char tmp[6];
                int n = 0;
                tmp[n++] = *p++;
                tmp[n++] = *p;
                if (tmp[1] >= '0' && tmp[1] <= '7')
                {
                    while (n < 4 && p[1] >= '0' && p[1] <= '7')
                        tmp[n++] = *++p;
                }
                else if (tmp[1] == 'x')
                {
                    while (n < 4 && printf_hex_val(p[1]) >= 0)
                        tmp[n++] = *++p;
                }
                tmp[n] = '\0';
                should_stop_escaped(tmp, false);
                continue;
            }
            if (*p != '%')
            {
                putchar((u8)*p);
                continue;
            }
            if (p[1] == '%')
            {
                putchar('%');
                p++;
                continue;
            }
            char spec[64];
            int sl = 0;
            spec[sl++] = *p++;
            while (*p && strchr("-+ #0", *p) && sl < 50)
                spec[sl++] = *p++;
            if (*p == '*')
            {
                int w = (argi < argc) ? atoi(argv[argi++]) : 0;
                sl += snprintf(spec + sl, sizeof(spec) - (usize)sl, "%d", w);
                p++;
            }
            else
            {
                while (*p >= '0' && *p <= '9' && sl < 50)
                    spec[sl++] = *p++;
            }
            if (*p == '.')
            {
                spec[sl++] = *p++;
                if (*p == '*')
                {
                    int pr = (argi < argc) ? atoi(argv[argi++]) : 0;
                    sl += snprintf(spec + sl, sizeof(spec) - (usize)sl, "%d", pr);
                    p++;
                }
                else
                {
                    while (*p >= '0' && *p <= '9' && sl < 50)
                        spec[sl++] = *p++;
                }
            }
            char conv = *p;
            if (!conv)
                break;
            const char *a = (argi < argc) ? argv[argi++] : "";
            if (conv == 'b')
            {
                if (should_stop_escaped(a, true))
                {
                    fflush(stdout);
                    return 0;
                }
            }
            else if (conv == 's')
            {
                spec[sl++] = 's';
                spec[sl] = '\0';
                printf(spec, a);
            }
            else if (conv == 'c')
            {
                spec[sl++] = 'c';
                spec[sl] = '\0';
                printf(spec, a[0] ? (int)(u8)a[0] : 0);
            }
            else if (conv == 'd' || conv == 'i')
            {
                spec[sl++] = 'l';
                spec[sl++] = 'l';
                spec[sl++] = conv;
                spec[sl] = '\0';
                printf(spec, (long long)printf_arg_i64(a));
            }
            else if (conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X')
            {
                spec[sl++] = 'l';
                spec[sl++] = 'l';
                spec[sl++] = conv;
                spec[sl] = '\0';
                printf(spec, (unsigned long long)printf_arg_u64(a));
            }
            else if (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' || conv == 'g' || conv == 'G')
            {
                spec[sl++] = conv;
                spec[sl] = '\0';
                printf(spec, strtod(a, NULL));
            }
            else
            {
                putchar((u8)conv);
            }
        }
        if (argi >= argc || argi == start_argi)
            break;
    }
    fflush(stdout);
    return 0;
}
static int getopts_last_ind__ = 1;
static int getopts_char_pos__ = 0;
void shell__reset_getopts(void)
{
    getopts_char_pos__ = 0;
}
static bool is_valid_var_name(const char *s)
{
    if (!s || !s[0])
        return false;
    if (!((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z') || s[0] == '_'))
        return false;
    for (int i = 1; s[i]; i++)
    {
        char c = s[i];
        bool is_ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!is_ok)
            return false;
    }
    return true;
}
static int builtin_run_getopts(int argc, char **argv)
{
    int idx = 1;
    if (idx < argc && strcmp(argv[idx], "--") == 0)
        idx++;
    if (argc - idx < 2)
    {
        fprintf(stderr, "sh: getopts: usage: getopts optstring name [arg...]\n");
        return 2;
    }
    const char *optstr = argv[idx];
    const char *varname = argv[idx + 1];
    if (!is_valid_var_name(varname))
    {
        fprintf(stderr, "sh: getopts: '%s': not a valid identifier\n", varname);
        return 2;
    }
    if (shell__is_readonly(varname))
    {
        fprintf(stderr, "sh: %s: is read only\n", varname);
        return 2;
    }
    char **args = (argc > idx + 2) ? (argv + idx + 2) : shell_pos_argv__;
    int nargs = (argc > idx + 2) ? (argc - (idx + 2)) : shell_pos_argc__;
    const char *oi = getenv("OPTIND");
    int optind = (oi && oi[0]) ? atoi(oi) : 1;
    if (optind < 1)
        optind = 1;
    if (optind != getopts_last_ind__)
        getopts_char_pos__ = 0;
    bool is_silent = (optstr[0] == ':');
    const char *opts = is_silent ? (optstr + 1) : optstr;
    if (optind > nargs || !args)
    {
        setenv(varname, "?", 1);
        unsetenv("OPTARG");
        getopts_char_pos__ = 0;
        getopts_last_ind__ = optind;
        return 1;
    }
    const char *cur = args[optind - 1];
    if (getopts_char_pos__ == 0)
    {
        if (!cur || cur[0] != '-' || cur[1] == '\0')
        {
            setenv(varname, "?", 1);
            unsetenv("OPTARG");
            getopts_last_ind__ = optind;
            return 1;
        }
        if (strcmp(cur, "--") == 0)
        {
            optind++;
            char nbuf[16];
            snprintf(nbuf, sizeof(nbuf), "%d", optind);
            setenv("OPTIND", nbuf, 1);
            getopts_last_ind__ = optind;
            getopts_char_pos__ = 0;
            setenv(varname, "?", 1);
            unsetenv("OPTARG");
            return 1;
        }
        getopts_char_pos__ = 1;
    }
    char c = cur[getopts_char_pos__];
    if (c == '\0')
    {
        optind++;
        char nbuf[16];
        snprintf(nbuf, sizeof(nbuf), "%d", optind);
        setenv("OPTIND", nbuf, 1);
        getopts_last_ind__ = optind;
        getopts_char_pos__ = 0;
        setenv(varname, "?", 1);
        unsetenv("OPTARG");
        return 1;
    }
    const char *spec = (c != ':') ? strchr(opts, c) : NULL;
    char ch_buf[2] = {c, '\0'};
    if (!spec)
    {
        if (cur[getopts_char_pos__ + 1] != '\0')
            getopts_char_pos__++;
        else
        {
            optind++;
            getopts_char_pos__ = 0;
        }
        char nbuf[16];
        snprintf(nbuf, sizeof(nbuf), "%d", optind);
        setenv("OPTIND", nbuf, 1);
        getopts_last_ind__ = optind;
        setenv(varname, "?", 1);
        if (is_silent)
            setenv("OPTARG", ch_buf, 1);
        else
        {
            unsetenv("OPTARG");
            fprintf(stderr, "%s: illegal option -- %c\n", shell_arg0__ ? shell_arg0__ : "sh", c);
        }
        return 0;
    }
    if (spec[1] == ':')
    {
        if (cur[getopts_char_pos__ + 1] != '\0')
        {
            setenv("OPTARG", cur + getopts_char_pos__ + 1, 1);
            optind++;
            getopts_char_pos__ = 0;
            char nbuf[16];
            snprintf(nbuf, sizeof(nbuf), "%d", optind);
            setenv("OPTIND", nbuf, 1);
            getopts_last_ind__ = optind;
            setenv(varname, ch_buf, 1);
            return 0;
        }
        if (optind < nargs)
        {
            setenv("OPTARG", args[optind] ? args[optind] : "", 1);
            optind += 2;
            getopts_char_pos__ = 0;
            char nbuf[16];
            snprintf(nbuf, sizeof(nbuf), "%d", optind);
            setenv("OPTIND", nbuf, 1);
            getopts_last_ind__ = optind;
            setenv(varname, ch_buf, 1);
            return 0;
        }
        optind++;
        getopts_char_pos__ = 0;
        char nbuf[16];
        snprintf(nbuf, sizeof(nbuf), "%d", optind);
        setenv("OPTIND", nbuf, 1);
        getopts_last_ind__ = optind;
        if (is_silent)
        {
            setenv(varname, ":", 1);
            setenv("OPTARG", ch_buf, 1);
        }
        else
        {
            setenv(varname, "?", 1);
            unsetenv("OPTARG");
            fprintf(stderr, "%s: option requires an argument -- %c\n", shell_arg0__ ? shell_arg0__ : "sh", c);
        }
        return 0;
    }
    if (cur[getopts_char_pos__ + 1] != '\0')
        getopts_char_pos__++;
    else
    {
        optind++;
        getopts_char_pos__ = 0;
    }
    char nbuf[16];
    snprintf(nbuf, sizeof(nbuf), "%d", optind);
    setenv("OPTIND", nbuf, 1);
    getopts_last_ind__ = optind;
    unsetenv("OPTARG");
    setenv(varname, ch_buf, 1);
    return 0;
}
struct ulimit_entry
{
    char flag_;
    const char *label_;
    i64 val_;
};
static struct ulimit_entry ulimit_tbl__[] = {
    {'c', "core file size (blocks, -c)       ", 0},
    {'d', "data seg size (kbytes, -d)        ", -1},
    {'f', "file size (blocks, -f)            ", -1},
    {'n', "open files (-n)                   ", 1024},
    {'s', "stack size (kbytes, -s)           ", 32768},
    {'t', "cpu time (seconds, -t)            ", -1},
    {'u', "max user processes (-u)           ", 4096},
    {'v', "virtual memory (kbytes, -v)       ", -1}};
static void ulimit_print_val(i64 val)
{
    if (val < 0)
        printf("unlimited\n");
    else
        printf("%lld\n", (long long)val);
}
static int builtin_run_ulimit(int argc, char **argv)
{
    bool is_all = false;
    char sel = 'f';
    int idx = 1;
    while (idx < argc && argv[idx][0] == '-' && argv[idx][1] != '\0')
    {
        if (strcmp(argv[idx], "--") == 0)
        {
            idx++;
            break;
        }
        for (int k = 1; argv[idx][k]; k++)
        {
            char c = argv[idx][k];
            if (c == 'H' || c == 'S')
                continue;
            if (c == 'a')
                is_all = true;
            else if (c == 'c' || c == 'd' || c == 'f' || c == 'n' || c == 's' || c == 't' || c == 'u' || c == 'v')
                sel = c;
            else
            {
                fprintf(stderr, "sh: ulimit: -%c: invalid option\n", c);
                return 2;
            }
        }
        idx++;
    }
    usize nent = sizeof(ulimit_tbl__) / sizeof(ulimit_tbl__[0]);
    if (is_all)
    {
        for (usize i = 0; i < nent; i++)
        {
            printf("%s", ulimit_tbl__[i].label_);
            ulimit_print_val(ulimit_tbl__[i].val_);
        }
        return 0;
    }
    struct ulimit_entry *ent = NULL;
    for (usize i = 0; i < nent; i++)
    {
        if (ulimit_tbl__[i].flag_ == sel)
        {
            ent = &ulimit_tbl__[i];
            break;
        }
    }
    if (!ent)
        return 1;
    if (idx >= argc)
    {
        ulimit_print_val(ent->val_);
        return 0;
    }
    const char *vstr = argv[idx];
    if (strcmp(vstr, "unlimited") == 0)
    {
        ent->val_ = -1;
        return 0;
    }
    char *endp = NULL;
    long long parsed = strtoll(vstr, &endp, 10);
    if (!endp || *endp != '\0' || parsed < 0)
    {
        fprintf(stderr, "sh: ulimit: %s: invalid number\n", vstr);
        return 1;
    }
    ent->val_ = (i64)parsed;
    return 0;
}
bool is_shell_posix_builtin_done(int argc, char **argv, int *out_rc)
{
    if (argc <= 0 || !argv || !argv[0] || !out_rc)
        return false;
    if (strcmp(argv[0], "[") == 0)
    {
        *out_rc = builtin_run_test(argc, argv, true);
        return true;
    }
    if (strcmp(argv[0], "test") == 0)
    {
        *out_rc = builtin_run_test(argc, argv, false);
        return true;
    }
    if (strcmp(argv[0], "printf") == 0)
    {
        *out_rc = builtin_run_printf(argc, argv);
        return true;
    }
    if (strcmp(argv[0], "getopts") == 0)
    {
        *out_rc = builtin_run_getopts(argc, argv);
        return true;
    }
    if (strcmp(argv[0], "ulimit") == 0)
    {
        *out_rc = builtin_run_ulimit(argc, argv);
        return true;
    }
    return false;
}

// end
