// cls.c
// last updated: 24/11/2026
#include <stdio.h>
#include <string.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    if (argc > 1 && is_help_flag(argv[1]))
    {
        static const char *const usage[] = {"cls [options]"};
        static const struct cmd_opt_doc opts[] = {
            {"-h, --help, /?, /h", "display this help and exit"}
        };
        static const struct cmd_help_spec spec = {"cls", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    // home cursor, clear viewport, and clear scrollback buffer
    printf("\033[H\033[2J\033[3J");
    fflush(stdout);
    return 0;
}

// end