// tee.c
// last updated: 17/11/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#define MAX_OUT_FILES 16
static void print_help(void)
{
    printf("Usage: tee [options] [file...]\n");
    printf("Copy standard input to each FILE, and also to standard output.\n\n");
    printf("Options (supports both UNIX; and DOS / flags):\n");
    printf("  -a, /a, /append      append to the given FILEs, do not overwrite\n");
    printf("  -h, --help, /?       display this help and exit\n\n");
}
int main(int argc, char **argv)
{
    bool is_append = false;
    int files_start = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-a") == 0 || strcmp(arg, "/a") == 0 || strcmp(arg, "/append") == 0)
            is_append = true;
        else
        {
            files_start = i;
            break;
        }
    }
    int file_fds[MAX_OUT_FILES];
    int num_fds = 0;
    int open_flags = O_WRONLY | O_CREAT | (is_append ? O_APPEND : O_TRUNC);
    if (files_start > 0)
    {
        for (int i = files_start; i < argc && num_fds < MAX_OUT_FILES; i++)
        {
            int fd = open(argv[i], open_flags, 0666);
            if (fd >= 0)
                file_fds[num_fds++] = fd;
            else
                printf("tee: '%s': %s\n", argv[i], strerror(errno));
        }
    }
    u8 buf[4096];
    int n;
    while ((n = read(0, buf, sizeof(buf))) > 0)
    {
        write(1, buf, n);
        for (int i = 0; i < num_fds; i++)
            write(file_fds[i], buf, n);
    }
    for (int i = 0; i < num_fds; i++)
        close(file_fds[i]);
    return 0;
}

// end