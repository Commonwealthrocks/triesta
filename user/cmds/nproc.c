// nproc.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>
static void print_usage(void)
{
    static const char *const usage[] = {"nproc [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"--all", "print the number of installed processors"},
        {"--ignore=N", "exclude N processing units if possible"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"nproc", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static int read_cpu_count(bool is_all)
{
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f)
        f = fopen("/System/Process/cpuinfo", "r");
    if (!f)
        return 1;
    int logical = 0;
    int online = 0;
    char line[256];
    while (fgets(line, (int)sizeof(line), f))
    {
        const char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (strncmp(p, "Logical cores:", 14) == 0)
            logical = atoi(p + 14);
        else if (strncmp(p, "Online cores:", 13) == 0)
            online = atoi(p + 13);
    }
    fclose(f);
    if (is_all)
        return (logical > 0) ? logical : ((online > 0) ? online : 1);
    return (online > 0) ? online : ((logical > 0) ? logical : 1);
}
static bool parse_u64_strict(const char *s, u64 *out_val)
{
    if (!s || !s[0] || s[0] == '-')
        return false;
    errno = 0;
    char *end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno != 0 || !end || *end != '\0')
        return false;
    *out_val = (u64)v;
    return true;
}
int main(int argc, char **argv)
{
    bool is_all = false;
    u64 ignore = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_usage();
            return 0;
        }
        if (strcmp(arg, "--all") == 0)
        {
            is_all = true;
            continue;
        }
        if (strncmp(arg, "--ignore=", 9) == 0)
        {
            if (!parse_u64_strict(arg + 9, &ignore))
            {
                cmd__err_line("nproc", "invalid number: '%s'", arg + 9);
                return 1;
            }
            continue;
        }
        if (strcmp(arg, "--ignore") == 0)
        {
            if (i + 1 >= argc || !parse_u64_strict(argv[++i], &ignore))
            {
                cmd__err_line("nproc", "invalid number for --ignore");
                return 1;
            }
            continue;
        }
        if (strcmp(arg, "--") == 0)
        {
            if (i + 1 < argc)
            {
                cmd__err_line("nproc", "extra operand '%s'", argv[i + 1]);
                return 1;
            }
            break;
        }
        if (arg[0] == '-')
        {
            cmd__err_line("nproc", "invalid option -- '%s'", arg);
            return 1;
        }
        cmd__err_line("nproc", "extra operand '%s'", arg);
        return 1;
    }
    u64 count = (u64)read_cpu_count(is_all);
    if (count > ignore)
        count -= ignore;
    else
        count = 1;
    printf("%llu\n", (unsigned long long)count);
    return 0;
}

// end