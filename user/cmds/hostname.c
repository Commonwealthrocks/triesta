// hostname.c
// last updated: 27/12/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"hostname [options]"};
    static const struct cmd_opt_doc opts[] = {
        {"-s, --short", "display the short host name"},
        {"-f, --fqdn", "display the host name"},
        {"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"hostname", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    bool is_short = false;
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            print_help();
            return 0;
        }
        if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--short") == 0)
            is_short = true;
        else if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--fqdn") == 0)
            is_short = false;
        else
        {
            cmd__err("hostname", "unsupported option '%s'", argv[i]);
            return 1;
        }
    }
    char buf[256];
    if (gethostname(buf, sizeof(buf)) != 0)
    {
        cmd__err_errno("hostname", errno, "cannot read hostname");
        return 1;
    }
    buf[sizeof(buf) - 1] = '\0';
    if (is_short)
    {
        char *dot = strchr(buf, '.');
        if (dot)
            *dot = '\0';
    }
    printf("%s\n", buf);
    return 0;
}

// end