// sync.c
// last updated: 23/12/2026
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
#include <fcntl.h>
#include <unistd.h>
static void print_usage(void)
{
    static const char *const usage[] = {"sync [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {{"-h, --help", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"sync", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
int main(int argc, char **argv)
{
    int arg_start = argc;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--") == 0)
        {
            arg_start = i + 1;
            break;
        }
        if (is_help_flag(argv[i]))
        {
            print_usage();
            return 0;
        }
        if (argv[i][0] == '-' && argv[i][1] != '\0')
        {
            cmd__err_line("sync", "invalid option -- '%s'", argv[i]);
            return 1;
        }
        arg_start = i;
        break;
    }
    if (arg_start >= argc)
    {
        sync();
        return 0;
    }
    int rc = 0;
    for (int i = arg_start; i < argc; i++)
    {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0)
        {
            cmd__err_errno_line("sync", errno, "%s", argv[i]);
            rc = 1;
            continue;
        }
        if (fsync(fd) < 0)
        {
            cmd__err_errno_line("sync", errno, "%s", argv[i]);
            rc = 1;
        }
        close(fd);
    }
    return rc;
}

// end