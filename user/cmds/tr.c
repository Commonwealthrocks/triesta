// tr.c
// last updated: 04/12/2026
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static int parse_escape(const char **io_p)
{
    const char *p = *io_p;
    if (*p != '\\' || !p[1])
    {
        (*io_p)++;
        return (unsigned char)*p;
    }
    p++;
    if (*p >= '0' && *p <= '7')
    {
        int val = 0;
        for (int k = 0; k < 3 && *p >= '0' && *p <= '7'; k++, p++)
            val = (val << 3) | (*p - '0');
        *io_p = p;
        return val & 0xFF;
    }
    char c = *p++;
    *io_p = p;
    switch (c)
    {
    case 'n':
        return '\n';
    case 'r':
        return '\r';
    case 't':
        return '\t';
    case 'a':
        return '\a';
    case 'b':
        return '\b';
    case 'f':
        return '\f';
    case 'v':
        return '\v';
    case '\\':
        return '\\';
    default:
        return (unsigned char)c;
    }
}
static int expand_set(const char *spec, u8 *out, int cap)
{
    int n = 0;
    const char *p = spec;
    while (*p && n < cap)
    {
        if (p[0] == '[' && p[1] == ':')
        {
            const char *end = strstr(p + 2, ":]");
            if (end)
            {
                char cls[16];
                usize cl = (usize)(end - (p + 2));
                if (cl >= sizeof(cls))
                    cl = sizeof(cls) - 1;
                memcpy(cls, p + 2, cl);
                cls[cl] = '\0';
                for (int c = 0; c < 256 && n < cap; c++)
                {
                    bool m = false;
                    if (strcmp(cls, "lower") == 0)
                        m = islower(c) != 0;
                    else if (strcmp(cls, "upper") == 0)
                        m = isupper(c) != 0;
                    else if (strcmp(cls, "alpha") == 0)
                        m = isalpha(c) != 0;
                    else if (strcmp(cls, "digit") == 0)
                        m = isdigit(c) != 0;
                    else if (strcmp(cls, "alnum") == 0)
                        m = isalnum(c) != 0;
                    else if (strcmp(cls, "space") == 0)
                        m = isspace(c) != 0;
                    else if (strcmp(cls, "blank") == 0)
                        m = (c == ' ' || c == '\t');
                    else if (strcmp(cls, "xdigit") == 0)
                        m = isxdigit(c) != 0;
                    else if (strcmp(cls, "print") == 0)
                        m = isprint(c) != 0;
                    else if (strcmp(cls, "punct") == 0)
                        m = ispunct(c) != 0;
                    else if (strcmp(cls, "cntrl") == 0)
                        m = iscntrl(c) != 0;
                    if (m)
                        out[n++] = (u8)c;
                }
                p = end + 2;
                continue;
            }
        }
        int c1 = parse_escape(&p);
        if (*p == '-' && p[1] != '\0')
        {
            p++;
            int c2 = parse_escape(&p);
            if (c1 <= c2)
            {
                for (int c = c1; c <= c2 && n < cap; c++)
                    out[n++] = (u8)c;
            }
            else
            {
                out[n++] = (u8)c1;
            }
        }
        else
        {
            out[n++] = (u8)c1;
        }
    }
    return n;
}
int main(int argc, char **argv)
{
    bool is_comp = false;
    bool is_del = false;
    bool is_squeeze = false;
    bool end_opts = false;
    const char *sets[2] = {NULL, NULL};
    int nsets = 0;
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
            static const char *const usage[] = {"tr [-c|-C] [-d] [-s] <set1> [set2]"};
            static const struct cmd_opt_doc opts[] = {
                {"-c, -C", "complement set1"},
                {"-d", "delete characters in set1"},
                {"-s", "squeeze repeated characters"}};
            static const struct cmd_help_spec spec = {"tr", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (!end_opts && a[0] == '-' && a[1] != '\0' && a[1] != '-')
        {
            for (int k = 1; a[k]; k++)
            {
                if (a[k] == 'c' || a[k] == 'C')
                    is_comp = true;
                else if (a[k] == 'd')
                    is_del = true;
                else if (a[k] == 's')
                    is_squeeze = true;
            }
            continue;
        }
        if (nsets < 2)
            sets[nsets++] = a;
    }
    if (nsets < 1)
    {
        cmd__usage_err("tr", "missing operand");
        return 1;
    }
    u8 s1[512];
    u8 s2[512];
    int n1 = expand_set(sets[0], s1, (int)sizeof(s1));
    int n2 = (nsets >= 2) ? expand_set(sets[1], s2, (int)sizeof(s2)) : 0;
    bool in_s1[256] = {false};
    for (int i = 0; i < n1; i++)
        in_s1[s1[i]] = true;
    if (is_comp)
    {
        n1 = 0;
        for (int c = 0; c < 256; c++)
        {
            in_s1[c] = !in_s1[c];
            if (in_s1[c])
                s1[n1++] = (u8)c;
        }
    }
    u8 map[256];
    bool sq_set[256] = {false};
    for (int c = 0; c < 256; c++)
        map[c] = (u8)c;
    if (!is_del && n2 > 0)
    {
        for (int i = 0; i < n1; i++)
            map[s1[i]] = s2[(i < n2) ? i : (n2 - 1)];
    }
    if (is_squeeze)
    {
        if (n2 > 0)
        {
            for (int i = 0; i < n2; i++)
                sq_set[s2[i]] = true;
        }
        else
        {
            for (int c = 0; c < 256; c++)
                sq_set[c] = in_s1[c];
        }
    }
    int last_out = -1;
    int ch;
    while ((ch = getchar()) != EOF)
    {
        if (is_del && in_s1[ch])
            continue;
        int out_c = is_del ? ch : (int)map[ch];
        if (is_squeeze && sq_set[out_c] && out_c == last_out)
            continue;
        putchar(out_c);
        last_out = out_c;
    }
    return 0;
}

// end