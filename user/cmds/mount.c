// mount.c
// last updated: 25/11/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {
        "mount",
        "mount <device> <mountpoint | drive: | auto> [ext2 | fat32]"};
    static const struct cmd_opt_doc opts[] = {
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"mount", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    if (argc == 1)
    {
        int fd = open("/System/Drivers/storage", O_RDONLY);
        if (fd < 0)
        {
            cmd__err("mount", "failed to open /System/Drivers/storage");
            return 1;
        }
        char buf[1024];
        isize n;
        while ((n = read(fd, buf, sizeof(buf) - 1)) > 0)
        {
            buf[n] = '\0';
            printf("%s", buf);
        }
        close(fd);
        printf("\n");
        return 0;
    }
    if (argc >= 2 && is_help_flag(argv[1]))
    {
        print_help();
        return 0;
    }
    if (argc < 3)
    {
        cmd__usage_err("mount", "missing device or mountpoint operand");
        return 1;
    }
    const char *fstype = (argc >= 4) ? argv[3] : "";
    i64 res = syscall3(SYS_MOUNT, (i64)argv[1], (i64)argv[2], (i64)fstype);
    if (res < 0)
    {
        cmd__err_errno("mount", (int)(-res), "failed to mount %s on %s", argv[1], argv[2]);
        return 1;
    }
    cmd__info("mount", "mounted %s on %s", argv[1], argv[2]);
    return 0;
}

// end