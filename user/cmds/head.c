// head.c
// last updated: 17/11/2026
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_help(void)
{
    printf("Usage: head [options] [file...]\n");
    printf("Print the first 10 lines of each FILE to standard output.\n");
    printf("With more than one FILE, precede each with a header giving the file name.\n");
    printf("With no FILE, or when FILE is -, read standard input.\n\n");
    printf("Options (supports both UNIX - and DOS / flags):\n");
    printf("  -n, /n <lines>       print the first <lines> lines instead of the first 10\n");
    printf("  -<lines>, /<lines>   print the first <lines> lines (e.g. -5, /20)\n");
    printf("  -h, --help, /?       display this help and exit\n\n");
}
static void head_stream(int fd, int max_lines)
{
    u8 ch = 0;
    int lines = 0;
    while (lines < max_lines && read(fd, &ch, 1) == 1)
    {
        putchar((int)ch);
        if (ch == '\n')
            lines++;
    }
}
int main(int argc, char **argv)
{
    int max_lines = 10;
    int files_start = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
        if ((strcmp(arg, "-n") == 0 || strcmp(arg, "/n") == 0 || strcmp(arg, "/lines") == 0) && i + 1 < argc)
        {
            max_lines = atoi(argv[++i]);
            if (max_lines <= 0)
                max_lines = 10;
        }
        else if ((arg[0] == '-' || arg[0] == '/') && arg[1] >= '0' && arg[1] <= '9')
        {
            max_lines = atoi(arg + 1);
            if (max_lines <= 0)
                max_lines = 10;
        }
        else
        {
            files_start = i;
            break;
        }
    }
    if (files_start == 0)
    {
        head_stream(0, max_lines);
        return 0;
    }
    bool is_multi = (argc - files_start > 1);
    for (int i = files_start; i < argc; i++)
    {
        const char *path = argv[i];
        int fd = 0;
        if (strcmp(path, "-") != 0)
        {
            fd = open(path, 0);
            if (fd < 0)
            {
                printf("head: cannot open '%s' for reading: %s\n\n", path, strerror(errno));
                continue;
            }
            struct stat st;
            if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
            {
                printf("head: error reading '%s': %s\n\n", path, strerror(EISDIR));
                close(fd);
                continue;
            }
        }
        if (is_multi)
            printf("==> %s <==\n", path);
        head_stream(fd, max_lines);
        if (fd != 0)
            close(fd);
        if (is_multi && i < argc - 1)
            printf("\n");
    }
    return 0;
}

// end