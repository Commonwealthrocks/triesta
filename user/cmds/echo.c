// echo.c
// last updated: 24/11/2026
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    if (argc <= 1)
    {
        printf("\n");
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0))
    {
        static const char *const usage[] = {"echo [options] [string...]"};
        static const struct cmd_opt_doc opts[] = {
            {"--help, /?", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"echo", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    for (int i = 1; i < argc; i++)
        printf("%s%s", argv[i], (i == argc - 1) ? "" : " ");
    printf("\n");
    return 0;
}

// end