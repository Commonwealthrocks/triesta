// printf.c
// last updated: 04/12/2026
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static int hex_val(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}
static bool print_escaped(const char *s, bool stop_on_c)
{
    while (*s)
    {
        if (*s != '\\' || !s[1])
        {
            putchar((unsigned char)*s++);
            continue;
        }
        s++;
        char c = *s++;
        if (stop_on_c && c == 'c')
            return true;
        if (c >= '0' && c <= '7')
        {
            int val = c - '0';
            int lim = (c == '0' && stop_on_c) ? 3 : 2;
            for (int k = 0; k < lim && *s >= '0' && *s <= '7'; k++)
                val = (val << 3) | (*s++ - '0');
            putchar(val & 0xFF);
            continue;
        }
        if (c == 'x')
        {
            int h1 = hex_val(*s);
            if (h1 >= 0)
            {
                s++;
                int h2 = hex_val(*s);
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
            putchar((unsigned char)c);
            break;
        }
    }
    return false;
}
static i64 arg_to_i64(const char *a)
{
    if (!a || !a[0])
        return 0;
    if ((a[0] == '\'' || a[0] == '"') && a[1] != '\0')
        return (unsigned char)a[1];
    return (i64)strtoll(a, NULL, 0);
}
static u64 arg_to_u64(const char *a)
{
    if (!a || !a[0])
        return 0;
    if ((a[0] == '\'' || a[0] == '"') && a[1] != '\0')
        return (unsigned char)a[1];
    return (u64)strtoull(a, NULL, 0);
}
int main(int argc, char **argv)
{
    int idx = 1;
    if (idx < argc && strcmp(argv[idx], "--") == 0)
        idx++;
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
                    while (n < 4 && hex_val(p[1]) >= 0)
                        tmp[n++] = *++p;
                }
                tmp[n] = '\0';
                print_escaped(tmp, false);
                continue;
            }
            if (*p != '%')
            {
                putchar((unsigned char)*p);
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
                if (print_escaped(a, true))
                    return 0;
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
                printf(spec, a[0] ? (int)(unsigned char)a[0] : 0);
            }
            else if (conv == 'd' || conv == 'i')
            {
                spec[sl++] = 'l';
                spec[sl++] = 'l';
                spec[sl++] = conv;
                spec[sl] = '\0';
                printf(spec, (long long)arg_to_i64(a));
            }
            else if (conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X')
            {
                spec[sl++] = 'l';
                spec[sl++] = 'l';
                spec[sl++] = conv;
                spec[sl] = '\0';
                printf(spec, (unsigned long long)arg_to_u64(a));
            }
            else if (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' || conv == 'g' || conv == 'G')
            {
                spec[sl++] = conv;
                spec[sl] = '\0';
                printf(spec, strtod(a, NULL));
            }
            else
            {
                putchar((unsigned char)conv);
            }
        }
        if (argi >= argc || argi == start_argi)
            break;
    }
    return 0;
}

// end