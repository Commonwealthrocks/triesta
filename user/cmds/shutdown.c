// shutdown.c
// last updated: 24/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_usage(void)
{
    static const char *const usage[] = {"shutdown [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"-s, /s, --poweroff", "power off the computer (default)"},
        {"-r, /r, --reboot", "reboot the computer"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"shutdown", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool should_reboot = false;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "/r") == 0 || strcmp(argv[i], "/R") == 0 || strcmp(argv[i], "--reboot") == 0)
            should_reboot = true;
        else if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "/s") == 0 || strcmp(argv[i], "/S") == 0 || strcmp(argv[i], "--poweroff") == 0)
            should_reboot = false;
        else if (is_help_flag(argv[i]))
        {
            print_usage();
            return 0;
        }
    }
    if (should_reboot)
    {
        cmd__info("shutdown", "restarting TriestaOS");
        if (reboot() < 0)
        {
            cmd__err("shutdown", "access is denied (administrator privileges required)");
            return 1;
        }
    }
    else
    {
        cmd__info("shutdown", "shutting down TriestaOS");
        if (poweroff() < 0)
        {
            cmd__err("shutdown", "access is denied (administrator privileges required)");
            return 1;
        }
    }
    return 0;
}

// end