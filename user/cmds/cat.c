// cat.c
// last updated: 17/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    bool is_numbered = false;
    const char *filenames[128];
    int num_files = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-n") == 0 || strcmp(argv[i], "/n") == 0 || strcmp(argv[i], "/N") == 0)
            is_numbered = true;
        else if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/h") == 0)
        {
            printf("usage: cat [options] [files...]\n\n");
            printf("Options:\n");
            printf("  -n, /n          Number all output lines\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
        else if (num_files < 128)
            filenames[num_files++] = argv[i];
    }
    if (num_files == 0)
        filenames[num_files++] = "-";
    int line_counter = 1;
    bool is_last_nl = true;
    for (int f = 0; f < num_files; f++)
    {
        int fd = 0;
        if (strcmp(filenames[f], "-") != 0)
        {
            fd = open(filenames[f], 0);
            if (fd < 0)
            {
                printf("\033[31mcat:\033[0m cannot open '%s': %s.\n\n", filenames[f], strerror(errno));
                continue;
            }
            struct stat st;
            if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
            {
                printf("\033[31mcat:\033[0m cannot open '%s': %s.\n\n", filenames[f], strerror(EISDIR));
                close(fd);
                continue;
            }
        }
        char buf[256];
        int read_bytes;
        bool is_line_start = true;
        while ((read_bytes = read(fd, buf, sizeof(buf) - 1)) > 0)
        {
            buf[read_bytes] = '\0';
            for (int k = 0; k < read_bytes; k++)
            {
                char ch = buf[k];
                if (is_numbered && is_line_start)
                {
                    printf("\033[36m%6d\033[0m  ", line_counter++);
                    is_line_start = false;
                }
                putchar(ch);
                if (ch == '\n')
                {
                    is_line_start = true;
                    is_last_nl = true;
                }
                else
                    is_last_nl = false;
            }
        }
        if (read_bytes < 0)
        {
            printf("\n\033[31mcat:\033[0m error reading '%s': %s.\n\n", filenames[f], strerror(errno));
            is_last_nl = true;
        }
        if (fd != 0)
            close(fd);
    }
    // ensure terminal prompt starts on a fresh line
    if (!is_last_nl)
        printf("\n");
    return 0;
}

// end