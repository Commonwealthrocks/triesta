// cls.c
// last updated: 04/12/2026
#include <stdio.h>
#include <string.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
int main(int argc, char **argv)
{
    if (argc > 1 && is_help_flag(argv[1]))
    {
        static const char *const usage[] = {"cls [options]"};
        static const struct cmd_opt_doc opts[] = {{"-h, --help, /?, /h", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"cls", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    printf("\033[H\033[2J\033[3J");
    fflush(stdout);
    return 0;
}

// end