// tty.c
// last updated: 27/12/2026
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"tty [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"-s, --silent, --quiet", "print nothing, only return an exit status"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"tty", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool is_silent = false;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--silent") == 0 || strcmp(argv[i], "--quiet") == 0)
            is_silent = true;
        else
        {
            cmd__err("tty", "unsupported option '%s'", argv[i]);
            return 2;
        }
    }
    char *name = ttyname(STDIN_FILENO);
    if (!name)
    {
        if (!is_silent)
            printf("not a tty\n");
        return 1;
    }
    if (!is_silent)
        printf("%s\n", name);
    return 0;
}

// end