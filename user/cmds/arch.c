// arch.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <sys/utsname.h>
static void print_usage(void)
{
    static const char *const usage[] = {"arch [options]"};
    static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"arch", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_usage();
            return 0;
        }
        if (strcmp(argv[i], "--") == 0)
        {
            if (i + 1 < argc)
            {
                cmd__err_line("arch", "extra operand '%s'", argv[i + 1]);
                return 1;
            }
            break;
        }
        cmd__err_line("arch", "invalid option -- '%s'", argv[i]);
        return 1;
    }
    struct utsname uts;
    if (uname(&uts) < 0)
    {
        cmd__err_errno_line("arch", errno, "uname");
        return 1;
    }
    printf("%s\n", uts.machine[0] ? uts.machine : "x86_64");
    return 0;
}

// end