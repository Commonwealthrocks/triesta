// seq.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <errno.h>
#include <math.h>
#include <stdlib.h>
static void print_usage(void)
{
    static const char *const usage[] = {
        "seq [options] <last>",
        "seq [options] <first> <last>",
        "seq [options] <first> <increment> <last>"};
    static const struct cmd_opt_doc opts[] = {
        {"-f, --format=FORMAT", "use printf-style floating-point format"},
        {"-s, --separator=STR", "use STR to separate numbers (default: \\n)"},
        {"-w, --equal-width", "equalize width by padding with leading zeroes"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"seq", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static bool is_valid_int_str(const char *s, i64 *out_val)
{
    if (!s || !s[0])
        return false;
    const char *p = s;
    if (*p == '+' || *p == '-')
        p++;
    if (*p < '0' || *p > '9')
        return false;
    while (*p >= '0' && *p <= '9')
        p++;
    if (*p != '\0')
        return false;
    errno = 0;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || !end || *end != '\0')
        return false;
    *out_val = (i64)v;
    return true;
}
static bool is_valid_double_str(const char *s, double *out_val)
{
    if (!s || !s[0])
        return false;
    errno = 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (errno != 0 || !end || *end != '\0' || isnan(v) || isinf(v))
        return false;
    *out_val = v;
    return true;
}
static int frac_digits(const char *s)
{
    const char *dot = strchr(s, '.');
    if (!dot)
        return 0;
    int n = 0;
    for (const char *p = dot + 1; *p >= '0' && *p <= '9'; p++)
        n++;
    return n;
}
static int int_width(i64 v)
{
    char tmp[32];
    return snprintf(tmp, sizeof(tmp), "%lld", (long long)v);
}
int main(int argc, char **argv)
{
    const char *sep = "\n";
    const char *fmt = NULL;
    bool is_equal_width = false;
    const char *nums[3];
    int nnums = 0;
    bool is_end_opts = false;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (!is_end_opts && strcmp(arg, "--") == 0)
        {
            is_end_opts = true;
            continue;
        }
        if (!is_end_opts && is_help_flag(arg))
        {
            print_usage();
            return 0;
        }
        if (!is_end_opts && (strcmp(arg, "-w") == 0 || strcmp(arg, "--equal-width") == 0))
        {
            is_equal_width = true;
            continue;
        }
        if (!is_end_opts && (strcmp(arg, "-s") == 0 || strcmp(arg, "--separator") == 0))
        {
            if (i + 1 >= argc)
            {
                cmd__usage_err("seq", "option requires an argument -- 's'");
                return 1;
            }
            sep = argv[++i];
            continue;
        }
        if (!is_end_opts && strncmp(arg, "-s", 2) == 0 && arg[2] != '\0')
        {
            sep = arg + 2;
            continue;
        }
        if (!is_end_opts && strncmp(arg, "--separator=", 12) == 0)
        {
            sep = arg + 12;
            continue;
        }
        if (!is_end_opts && (strcmp(arg, "-f") == 0 || strcmp(arg, "--format") == 0))
        {
            if (i + 1 >= argc)
            {
                cmd__usage_err("seq", "option requires an argument -- 'f'");
                return 1;
            }
            fmt = argv[++i];
            continue;
        }
        if (!is_end_opts && strncmp(arg, "-f", 2) == 0 && arg[2] != '\0')
        {
            fmt = arg + 2;
            continue;
        }
        if (!is_end_opts && strncmp(arg, "--format=", 9) == 0)
        {
            fmt = arg + 9;
            continue;
        }
        if (!is_end_opts && arg[0] == '-' && (arg[1] < '0' || arg[1] > '9') && arg[1] != '.')
        {
            cmd__err_line("seq", "invalid option -- '%s'", arg);
            return 1;
        }
        if (nnums >= 3)
        {
            cmd__err_line("seq", "extra operand '%s'", arg);
            return 1;
        }
        nums[nnums++] = arg;
    }
    if (nnums == 0)
    {
        cmd__usage_err("seq", "missing operand");
        return 1;
    }
    const char *s_first = (nnums >= 2) ? nums[0] : "1";
    const char *s_incr = (nnums == 3) ? nums[1] : "1";
    const char *s_last = nums[nnums - 1];
    i64 i_first = 1, i_incr = 1, i_last = 0;
    if (!fmt && is_valid_int_str(s_first, &i_first) && is_valid_int_str(s_incr, &i_incr) && is_valid_int_str(s_last, &i_last))
    {
        if (i_incr == 0)
        {
            cmd__err_line("seq", "invalid zero increment value: '%s'", s_incr);
            return 1;
        }
        int width = 0;
        if (is_equal_width)
        {
            int w1 = int_width(i_first);
            int w2 = int_width(i_last);
            width = (w1 > w2) ? w1 : w2;
        }
        bool is_first_out = true;
        for (i64 v = i_first; (i_incr > 0) ? (v <= i_last) : (v >= i_last);)
        {
            if (!is_first_out)
                fputs(sep, stdout);
            if (is_equal_width)
                printf("%0*lld", width, (long long)v);
            else
                printf("%lld", (long long)v);
            is_first_out = false;
            if (i_incr > 0 && v > i_last - i_incr)
                break;
            if (i_incr < 0 && v < i_last - i_incr)
                break;
            v += i_incr;
        }
        if (!is_first_out)
            putchar('\n');
        return 0;
    }
    double d_first = 1.0, d_incr = 1.0, d_last = 0.0;
    if (!is_valid_double_str(s_first, &d_first) || !is_valid_double_str(s_incr, &d_incr) || !is_valid_double_str(s_last, &d_last))
    {
        cmd__err_line("seq", "invalid floating point argument");
        return 1;
    }
    if (d_incr == 0.0)
    {
        cmd__err("seq", "invalid zero increment value: '%s'\n", s_incr);
        return 1;
    }
    char auto_fmt[32];
    if (!fmt)
    {
        int p1 = frac_digits(s_first);
        int p2 = frac_digits(s_incr);
        int p3 = frac_digits(s_last);
        int prec = (p1 > p2) ? p1 : p2;
        if (p3 > prec)
            prec = p3;
        if (is_equal_width)
        {
            char b1[64], b2[64];
            int w1 = snprintf(b1, sizeof(b1), "%.*f", prec, d_first);
            int w2 = snprintf(b2, sizeof(b2), "%.*f", prec, d_last);
            int w = (w1 > w2) ? w1 : w2;
            snprintf(auto_fmt, sizeof(auto_fmt), "%%0%d.%df", w, prec);
        }
        else
        {
            snprintf(auto_fmt, sizeof(auto_fmt), "%%.%df", prec);
        }
        fmt = auto_fmt;
    }
    bool is_first_out = true;
    double eps = fabs(d_incr) * 1e-9;
    for (i64 step = 0;; step++)
    {
        double v = d_first + (double)step * d_incr;
        if (d_incr > 0.0 && v > d_last + eps)
            break;
        if (d_incr < 0.0 && v < d_last - eps)
            break;
        if (!is_first_out)
            fputs(sep, stdout);
        printf(fmt, v);
        is_first_out = false;
    }
    if (!is_first_out)
        putchar('\n');
    return 0;
}

// end