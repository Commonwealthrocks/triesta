// uname.c
// last updated: 20/12/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <triesta_types.h>
#include <unistd.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"uname [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"-a, --all", "print all information in order"},
        {"-s, --sysname", "print kernel or operating system name"},
        {"-n, --nodename", "print network node hostname"},
        {"-r, --release", "print kernel release"},
        {"-v, --version", "print kernel build version"},
        {"-m, --machine", "print machine hardware architecture"},
        {"-p, --processor", "print processor architecture"},
        {"-i, --hardware-platform", "print hardware platform"},
        {"-o, --os", "print operating system"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"uname", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool is_s = false;
    bool is_n = false;
    bool is_r = false;
    bool is_v = false;
    bool is_m = false;
    bool is_p = false;
    bool is_i = false;
    bool is_o = false;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "--all") == 0)
            is_s = is_n = is_r = is_v = is_m = is_p = is_i = is_o = true;
        else if (strcmp(arg, "--sysname") == 0 || strcmp(arg, "--kernel-name") == 0)
            is_s = true;
        else if (strcmp(arg, "--nodename") == 0)
            is_n = true;
        else if (strcmp(arg, "--release") == 0 || strcmp(arg, "--kernel-release") == 0)
            is_r = true;
        else if (strcmp(arg, "--version") == 0 || strcmp(arg, "--kernel-version") == 0)
            is_v = true;
        else if (strcmp(arg, "--machine") == 0)
            is_m = true;
        else if (strcmp(arg, "--processor") == 0)
            is_p = true;
        else if (strcmp(arg, "--hardware-platform") == 0)
            is_i = true;
        else if (strcmp(arg, "--os") == 0 || strcmp(arg, "--operating-system") == 0)
            is_o = true;
        else if (arg[0] == '-' && arg[1] != '-' && arg[1] != '\0')
        {
            for (const char *c = arg + 1; *c; c++)
            {
                if (*c == 'a')
                    is_s = is_n = is_r = is_v = is_m = is_p = is_i = is_o = true;
                else if (*c == 's')
                    is_s = true;
                else if (*c == 'n')
                    is_n = true;
                else if (*c == 'r')
                    is_r = true;
                else if (*c == 'v')
                    is_v = true;
                else if (*c == 'm')
                    is_m = true;
                else if (*c == 'p')
                    is_p = true;
                else if (*c == 'i')
                    is_i = true;
                else if (*c == 'o')
                    is_o = true;
            }
        }
    }
    if (!is_s && !is_n && !is_r && !is_v && !is_m && !is_p && !is_i && !is_o)
        is_s = true;
    struct utsname u;
    memset(&u, 0, sizeof(u));
    if (uname(&u) != 0)
    {
        strcpy(u.sysname, "TriestaOS");
        strcpy(u.nodename, "triesta");
        strcpy(u.release, "0.2.0-smp");
        strcpy(u.version, "#1 SMP x86_64");
        strcpy(u.machine, "x86_64");
    }
    const char *fields[] = {
        is_s ? u.sysname : NULL,
        is_n ? u.nodename : NULL,
        is_r ? u.release : NULL,
        is_v ? u.version : NULL,
        is_m ? u.machine : NULL,
        is_p ? u.machine : NULL,
        is_i ? u.machine : NULL,
        is_o ? u.sysname : NULL};
    bool has_space = false;
    for (usize i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
    {
        if (fields[i])
        {
            printf("%s%s", has_space ? " " : "", fields[i]);
            has_space = true;
        }
    }
    printf("\n");
    cmd__tty_gap();
    return 0;
}

// end