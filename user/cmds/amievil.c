// amievil.c
// last updated: 25/11/2026
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    bool is_verbose = false;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"amievil [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-v, /v, --lyrics", "print extended output"},
                {"-h, --help, /?, /h", "display this help and exit"}
            };
            static const struct cmd_help_spec spec = {"amievil", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "/v") == 0 || strcmp(argv[i], "/V") == 0 || strcmp(argv[i], "--lyrics") == 0)
            is_verbose = true;
    }
    int uid = getuid();
    int euid = geteuid();
    char username[32] = {0};
    if (getusername(username, sizeof(username)) != 0 || username[0] == '\0')
        cmd__uid_to_name((u32)uid, username, sizeof(username));
    cmd__info_line("amievil", "user %s (UID %d, EUID %d)", username, uid, euid);
    if (euid == 0)
        cmd__info_line("amievil", "yes, you are (administrator user)");
    else
    {
        cmd__info_line("amievil", "no, just an ordinary mortal (non-administrator user)");
        cmd__info_line("amievil", "hint: run 'krnl amievil' to elevate");
    }
    if (is_verbose)
        printf("\"Am I Evil? Yes I am!\"\n\"Am I Evil? I am man, yes I am!\"\n");
    printf("\n");
    return (euid == 0) ? 0 : 1;
}

// end