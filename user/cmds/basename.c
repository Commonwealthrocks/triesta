// basename.c
// last updated: 04/12/2026
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static void print_base(const char *path, const char *suffix, bool zero_end)
{
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path ? path : "");
    usize len = strlen(buf);
    while (len > 1 && (buf[len - 1] == '/' || buf[len - 1] == '\\'))
        buf[--len] = '\0';
    if (len == 0)
    {
        printf(".%c", zero_end ? '\0' : '\n');
        return;
    }
    if (len == 1 && (buf[0] == '/' || buf[0] == '\\'))
    {
        printf("/%c", zero_end ? '\0' : '\n');
        return;
    }
    char *s = strrchr(buf, '/');
    char *b = strrchr(buf, '\\');
    char *sep = (b && (!s || b > s)) ? b : s;
    char *base = sep ? (sep + 1) : buf;
    if (suffix && suffix[0])
    {
        usize blen = strlen(base);
        usize slen = strlen(suffix);
        if (blen > slen && strcmp(base + blen - slen, suffix) == 0)
            base[blen - slen] = '\0';
    }
    printf("%s%c", base, zero_end ? '\0' : '\n');
}
int main(int argc, char **argv)
{
    bool is_multi = false;
    bool zero_end = false;
    const char *suffix = NULL;
    int first = argc;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0)
        {
            first = i + 1;
            break;
        }
        if (is_help_flag(a))
        {
            static const char *const usage[] = {"basename <name> [suffix]", "basename -a [-s suffix] <name...>"};
            static const struct cmd_opt_doc opts[] = {
                {"-a", "support multiple arguments"},
                {"-s <suffix>", "remove trailing suffix"},
                {"-z", "end output lines with NUL"}};
            static const struct cmd_help_spec spec = {"basename", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (strcmp(a, "-a") == 0 || strcmp(a, "--multiple") == 0)
            is_multi = true;
        else if (strcmp(a, "-z") == 0 || strcmp(a, "--zero") == 0)
            zero_end = true;
        else if (strcmp(a, "-s") == 0 && i + 1 < argc)
        {
            suffix = argv[++i];
            is_multi = true;
        }
        else if (strncmp(a, "-s", 2) == 0 && a[2] != '\0')
        {
            suffix = a + 2;
            is_multi = true;
        }
        else
        {
            first = i;
            break;
        }
    }
    if (first >= argc)
    {
        cmd__usage_err("basename", "missing operand");
        return 1;
    }
    if (!is_multi)
    {
        const char *suf = (first + 1 < argc) ? argv[first + 1] : suffix;
        print_base(argv[first], suf, zero_end);
        return 0;
    }
    for (int i = first; i < argc; i++)
        print_base(argv[i], suffix, zero_end);
    return 0;
}

// end