// builtin_posix.c
// last updated: 03/12/2026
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
        static const struct cmd_opt_doc opts[] = {{"-h, --help, /?", "display this help and exit"}};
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
    return false;
}

// end
