// wc.c
// last updated: 29/11/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
static void print_help(void)
{
    static const char *const usage[] = {"wc [options] [file...]"};
    static const struct cmd_opt_doc opts[] = {
        {"-l, /l, /lines", "print newline counts"},
        {"-w, /w, /words", "print word counts"},
        {"-c, /c, /bytes", "print byte counts"},
        {"-m, /m, /chars", "print character counts"},
        {"-h, --help, /?, /h", "display this help and exit"}};
    static const struct cmd_help_spec spec = {"wc", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
    cmd__print_help(&spec);
}
static void print_counts(bool show_l, bool show_w, bool show_c, i64 lines, i64 words, i64 bytes, const char *label)
{
    bool is_printed = false;
    if (show_l)
    {
        printf("%7lld", (long long)lines);
        is_printed = true;
    }
    if (show_w)
    {
        printf("%s%7lld", is_printed ? " " : "", (long long)words);
        is_printed = true;
    }
    if (show_c)
        printf("%s%7lld", is_printed ? " " : "", (long long)bytes);
    if (label && label[0])
        printf(" %s", label);
    printf("\n");
}
static void count_stream(int fd, const char *label, bool show_l, bool show_w, bool show_c, i64 *out_l, i64 *out_w, i64 *out_c)
{
    u8 buf[4096];
    i64 lines = 0, words = 0, bytes = 0;
    bool is_in_word = false;
    int n;
    while ((n = read(fd, buf, sizeof(buf))) > 0)
    {
        bytes += n;
        for (int i = 0; i < n; i++)
        {
            u8 ch = buf[i];
            if (ch == '\n')
                lines++;
            if (isspace(ch))
                is_in_word = false;
            else if (!is_in_word)
            {
                is_in_word = true;
                words++;
            }
        }
    }
    *out_l += lines;
    *out_w += words;
    *out_c += bytes;
    print_counts(show_l, show_w, show_c, lines, words, bytes, label);
}
int main(int argc, char **argv)
{
    bool show_l = false, show_w = false, show_c = false;
    const char *files[256];
    int nfiles = 0;
    bool end_opts = false;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (!end_opts && strcmp(arg, "--") == 0)
        {
            end_opts = true;
            continue;
        }
        if (!end_opts && (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0))
        {
            print_help();
            return 0;
        }
        if (!end_opts && (strcmp(arg, "/l") == 0 || strcmp(arg, "/lines") == 0 || strcmp(arg, "--lines") == 0))
            show_l = true;
        else if (!end_opts && (strcmp(arg, "/w") == 0 || strcmp(arg, "/words") == 0 || strcmp(arg, "--words") == 0))
            show_w = true;
        else if (!end_opts && (strcmp(arg, "/c") == 0 || strcmp(arg, "/bytes") == 0 || strcmp(arg, "--bytes") == 0 || strcmp(arg, "/m") == 0 || strcmp(arg, "/chars") == 0 || strcmp(arg, "--chars") == 0))
            show_c = true;
        else if (!end_opts && strcmp(arg, "/lwc") == 0)
            show_l = show_w = show_c = true;
        else if (!end_opts && arg[0] == '-' && arg[1] != '\0' && arg[1] != '-')
        {
            bool ok = true;
            for (int k = 1; arg[k]; k++)
            {
                if (arg[k] == 'l')
                    show_l = true;
                else if (arg[k] == 'w')
                    show_w = true;
                else if (arg[k] == 'c' || arg[k] == 'm')
                    show_c = true;
                else
                {
                    ok = false;
                    break;
                }
            }
            if (!ok && nfiles < 256)
                files[nfiles++] = arg;
        }
        else if (nfiles < 256)
        {
            files[nfiles++] = arg;
        }
    }
    if (!show_l && !show_w && !show_c)
        show_l = show_w = show_c = true;
    i64 tot_l = 0, tot_w = 0, tot_c = 0;
    int file_count = 0;
    if (nfiles == 0)
    {
        count_stream(0, "", show_l, show_w, show_c, &tot_l, &tot_w, &tot_c);
        return 0;
    }
    bool had_err = false;
    for (int i = 0; i < nfiles; i++)
    {
        const char *path = files[i];
        if (strcmp(path, "-") == 0)
        {
            count_stream(0, "-", show_l, show_w, show_c, &tot_l, &tot_w, &tot_c);
            file_count++;
            continue;
        }
        int fd = open(path, 0);
        if (fd < 0)
        {
            cmd__err_errno_line("wc", errno, "'%s'", path);
            had_err = true;
            continue;
        }
        struct stat st;
        if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
        {
            cmd__err_errno_line("wc", EISDIR, "'%s'", path);
            had_err = true;
            close(fd);
            continue;
        }
        count_stream(fd, path, show_l, show_w, show_c, &tot_l, &tot_w, &tot_c);
        close(fd);
        file_count++;
    }
    if (file_count > 1)
        print_counts(show_l, show_w, show_c, tot_l, tot_w, tot_c, "total");
    if (had_err)
        fprintf(stderr, "\n");
    return had_err ? 1 : 0;
}

// end