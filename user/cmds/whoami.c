// whoami.c
// last updated: 25/11/2026
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    if (argc > 1 && is_help_flag(argv[1]))
    {
        static const char *const usage[] = {"whoami [options]"};
        static const struct cmd_opt_doc opts[] = {
            {"-h, --help, /?, /h", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"whoami", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    char username[32] = {0};
    if (getusername(username, sizeof(username)) == 0 && username[0])
        printf("%s\n", username);
    else
    {
        cmd__uid_to_name((u32)geteuid(), username, sizeof(username));
        printf("%s\n", username);
    }
    cmd__tty_gap();
    return 0;
}

// end