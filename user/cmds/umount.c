// umount.c
// last updated: 24/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"umount <mountpoint | drive:>"};
    static const struct cmd_opt_doc opts[] = {
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"umount", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    if (argc >= 2 && is_help_flag(argv[1]))
    {
        print_help();
        return 0;
    }
    if (argc < 2)
    {
        cmd__usage_err("umount", "missing mountpoint operand");
        return 1;
    }
    i64 res = syscall1(SYS_UMOUNT, (i64)argv[1]);
    if (res < 0)
    {
        cmd__err_errno("umount", (int)(-res), "failed to unmount %s", argv[1]);
        return 1;
    }
    cmd__info("umount", "unmounted %s", argv[1]);
    return 0;
}

// end