// cat.c
// last updated: 25/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
int main(int argc, char **argv)
{
    bool is_numbered = false;
    const char *filenames[128];
    int num_files = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-n") == 0 || strcmp(argv[i], "/n") == 0 || strcmp(argv[i], "/N") == 0)
            is_numbered = true;
        else if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"cat [options] [files...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-n, /n, /N", "number all output lines"},
                {"-h, --help, /?, /h", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"cat", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else if (num_files < 128)
            filenames[num_files++] = argv[i];
    }
    if (num_files == 0)
        filenames[num_files++] = "-";
    int line_counter = 1;
    bool is_last_nl = true;
    bool had_err = false;
    for (int f = 0; f < num_files; f++)
    {
        int fd = 0;
        if (strcmp(filenames[f], "-") != 0)
        {
            fd = open(filenames[f], 0);
            if (fd < 0)
            {
                cmd__err_errno_line("cat", errno, "cannot open '%s'", filenames[f]);
                had_err = true;
                continue;
            }
            struct stat st;
            if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
            {
                cmd__err_errno_line("cat", EISDIR, "cannot open '%s'", filenames[f]);
                had_err = true;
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
                    printf("%6d  ", line_counter++);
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
            if (!is_last_nl)
                putchar('\n');
            cmd__err_errno_line("cat", errno, "error reading '%s'", filenames[f]);
            had_err = true;
            is_last_nl = true;
        }
        if (fd != 0)
            close(fd);
    }
    if (!is_last_nl)
        printf("\n");
    if (had_err)
        fprintf(stderr, "\n");
    return had_err ? 1 : 0;
}

// end