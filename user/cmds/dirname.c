// dirname.c
// last updated: 04/12/2026
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static void print_dir(const char *path, bool zero_end)
{
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path ? path : "");
    usize len = strlen(buf);
    while (len > 1 && (buf[len - 1] == '/' || buf[len - 1] == '\\'))
        buf[--len] = '\0';
    char *s = strrchr(buf, '/');
    char *b = strrchr(buf, '\\');
    char *sep = (b && (!s || b > s)) ? b : s;
    if (!sep)
    {
        printf(".%c", zero_end ? '\0' : '\n');
        return;
    }
    while (sep > buf && (*sep == '/' || *sep == '\\'))
        sep--;
    if (sep == buf && (*sep == '/' || *sep == '\\'))
        buf[1] = '\0';
    else
        sep[1] = '\0';
    printf("%s%c", buf, zero_end ? '\0' : '\n');
}
int main(int argc, char **argv)
{
    bool zero_end = false;
    int first = argc;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--") == 0)
        {
            first = i + 1;
            break;
        }
        if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"dirname [-z] <name...>"};
            static const struct cmd_opt_doc opts[] = {{"-z", "end output lines with NUL"}};
            static const struct cmd_help_spec spec = {"dirname", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (strcmp(argv[i], "-z") == 0 || strcmp(argv[i], "--zero") == 0)
            zero_end = true;
        else
        {
            first = i;
            break;
        }
    }
    if (first >= argc)
    {
        cmd__usage_err("dirname", "missing operand");
        return 1;
    }
    for (int i = first; i < argc; i++)
        print_dir(argv[i], zero_end);
    return 0;
}

// end