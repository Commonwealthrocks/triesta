// cat.c
// last updated: 26/12/2026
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
    bool end_opts = false;
    const char **filenames = (const char **)malloc(sizeof(char *) * (usize)(argc > 1 ? argc : 1));
    if (!filenames)
    {
        cmd__err_errno("cat", ENOMEM, "out of memory");
        return 1;
    }
    int num_files = 0;
    for (int i = 1; i < argc; i++)
    {
        if (!end_opts && strcmp(argv[i], "--") == 0)
        {
            end_opts = true;
            continue;
        }
        if (!end_opts)
        {
            if (strcmp(argv[i], "-n") == 0)
            {
                is_numbered = true;
                continue;
            }
            if (strcmp(argv[i], "-u") == 0)
                continue;
            if (is_help_flag(argv[i]))
            {
                static const char *const usage[] = {"cat [options] [files...]"};
                static const struct cmd_opt_doc opts[] = {
                    {"-n", "number all output lines"},
                    {"-u", "unbuffered output (POSIX)"},
                    {"-h, --help", "display this help and exit"}};
                static const struct cmd_help_spec spec = {"cat", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
                cmd__print_help(&spec);
                return 0;
            }
        }
        filenames[num_files++] = argv[i];
    }
    if (num_files == 0)
        filenames[num_files++] = "-";
    int line_counter = 1;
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
        char buf[4096];
        int read_bytes;
        bool is_line_start = true;
        while ((read_bytes = read(fd, buf, sizeof(buf))) > 0)
        {
            if (!is_numbered)
            {
                fwrite(buf, 1, (usize)read_bytes, stdout);
            }
            else
            {
                for (int k = 0; k < read_bytes; k++)
                {
                    char ch = buf[k];
                    if (is_line_start)
                    {
                        printf("%6d\t", line_counter++);
                        is_line_start = false;
                    }
                    putchar(ch);
                    if (ch == '\n')
                        is_line_start = true;
                }
            }
        }
        if (read_bytes < 0)
        {
            cmd__err_errno_line("cat", errno, "error reading '%s'", filenames[f]);
            had_err = true;
        }
        if (fd != 0)
            close(fd);
    }
    fflush(stdout);
    return had_err ? 1 : 0;
}

// end