// touch.c
// last updated: 17/11/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include <utime.h>
#include "cmd_common.h"
static void print_help(void)
{
    printf("Usage: touch [options] <file...>\n");
    printf("Update timestamps of each FILE to the current time, creating empty files as needed.\n\n");
    printf("Options (supports both UNIX; and DOS / flags):\n");
    printf("  -c, /c, /no-create   Do not create any files\n");
    printf("  -h, --help, /?       Display this help and exit\n\n");
}
int main(int argc, char **argv)
{
    bool is_no_create = false;
    const char *files[128];
    int nfiles = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (is_help_flag(arg))
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-c") == 0 || strcmp(arg, "/c") == 0 || strcmp(arg, "/no-create") == 0)
            is_no_create = true;
        else if (nfiles < 128)
            files[nfiles++] = arg;
    }
    if (nfiles == 0)
    {
        printf("touch: missing file operand\n");
        printf("Try 'touch --help' or 'touch /?' for more information.\n\n");
        return 1;
    }
    int ret = 0;
    for (int i = 0; i < nfiles; i++)
    {
        const char *path = files[i];
        struct stat st;
        if (stat(path, &st) == 0)
        {
            if (utime(path, NULL) != 0)
            {
                printf("touch: cannot update timestamps on '%s': %s\n\n", path, strerror(errno));
                ret = 1;
            }
        }
        else if (!is_no_create)
        {
            int wfd = open(path, O_WRONLY | O_CREAT, 0666);
            if (wfd < 0)
            {
                printf("touch: cannot touch '%s': %s\n\n", path, strerror(errno));
                ret = 1;
            }
            else
                close(wfd);
        }
    }
    return ret;
}

// end