// host.c
// last updated: 05/12/2026
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <triesta_types.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
int main(int argc, char **argv)
{
    if (argc >= 2 && is_help_flag(argv[1]))
    {
        static const char *const usage[] = {"host <domain>"};
        static const struct cmd_opt_doc opts[] = {
            {"-h, --help, /?, /h", "display this help and exit"}};
        static const struct cmd_help_spec spec = {"host", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
        cmd__print_help(&spec);
        return 0;
    }
    if (argc < 2)
    {
        cmd__usage_err("host", "missing domain operand");
        return 1;
    }
    struct hostent *host = gethostbyname(argv[1]);
    if (!host)
    {
        cmd__err("host", "'%s': host not found", argv[1]);
        return 1;
    }
    u32 ip = *(u32 *)host->h_addr;
    printf("%s has address %u.%u.%u.%u\n\n", argv[1], ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF);
    return 0;
}

// end