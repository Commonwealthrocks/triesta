// dmesg.c
// last updated: 17/12/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
    {
        if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"dmesg"};
            static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"dmesg", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        cmd__err_errno("dmesg", EINVAL, argv[i]);
        return 1;
    }
    int fd = open("/proc/kmsg", O_RDONLY);
    if (fd < 0)
    {
        cmd__err_errno("dmesg", errno, "cannot read kernel log (root only)");
        return 1;
    }
    char buf[4096];
    bool has_nl = true;
    for (;;)
    {
        isize n = read(fd, buf, sizeof(buf));
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            cmd__err_errno("dmesg", errno, "read failed");
            close(fd);
            return 1;
        }
        if (n == 0)
            break;
        isize off = 0;
        while (off < n)
        {
            isize w = write(1, buf + off, (usize)(n - off));
            if (w <= 0)
            {
                close(fd);
                return 1;
            }
            off += w;
        }
        has_nl = (buf[n - 1] == '\n');
    }
    close(fd);
    if (!has_nl)
        write(1, "\n", 1);
    return 0;
}

// end