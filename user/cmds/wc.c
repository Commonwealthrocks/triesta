// wc.c
// last updated: 17/11/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
static void print_help(void)
{
    printf("Usage: wc [options] [file...]\n");
    printf("Print newline, word, and byte counts for each FILE, and a total line if\n");
    printf("more than one FILE is specified. With no FILE, or when FILE is -, read standard input.\n\n");
    printf("Options (supports both UNIX; and DOS / flags):\n");
    printf("  -l, /l, /lines       print the newline counts\n");
    printf("  -w, /w, /words       print the word counts\n");
    printf("  -c, /c, /bytes       print the byte counts\n");
    printf("  -m, /m, /chars       print the character counts\n");
    printf("  -h, --help, /?       display this help and exit\n\n");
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
    int files_start = 0;
    for (int i = 1; i < argc; i++)
    {
        char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "/?") == 0 || strcmp(arg, "/h") == 0 || strcmp(arg, "/help") == 0)
        {
            print_help();
            return 0;
        }
        if (strcmp(arg, "-l") == 0 || strcmp(arg, "/l") == 0 || strcmp(arg, "/lines") == 0)
            show_l = true;
        else if (strcmp(arg, "-w") == 0 || strcmp(arg, "/w") == 0 || strcmp(arg, "/words") == 0)
            show_w = true;
        else if (strcmp(arg, "-c") == 0 || strcmp(arg, "/c") == 0 || strcmp(arg, "/bytes") == 0 || strcmp(arg, "-m") == 0 || strcmp(arg, "/m") == 0 || strcmp(arg, "/chars") == 0)
            show_c = true;
        else if (strcmp(arg, "-lwc") == 0 || strcmp(arg, "-clw") == 0 || strcmp(arg, "/lwc") == 0)
            show_l = show_w = show_c = true;
        else
        {
            files_start = i;
            break;
        }
    }
    if (!show_l && !show_w && !show_c)
        show_l = show_w = show_c = true;
    i64 tot_l = 0, tot_w = 0, tot_c = 0;
    int file_count = 0;
    if (files_start == 0)
    {
        count_stream(0, "", show_l, show_w, show_c, &tot_l, &tot_w, &tot_c);
        return 0;
    }
    for (int i = files_start; i < argc; i++)
    {
        const char *path = argv[i];
        if (strcmp(path, "-") == 0)
        {
            count_stream(0, "-", show_l, show_w, show_c, &tot_l, &tot_w, &tot_c);
            file_count++;
            continue;
        }
        int fd = open(path, 0);
        if (fd < 0)
        {
            printf("wc: '%s': %s\n", path, strerror(errno));
            continue;
        }
        struct stat st;
        if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
        {
            printf("wc: '%s': %s\n", path, strerror(EISDIR));
            close(fd);
            continue;
        }
        count_stream(fd, path, show_l, show_w, show_c, &tot_l, &tot_w, &tot_c);
        close(fd);
        file_count++;
    }
    if (file_count > 1)
        print_counts(show_l, show_w, show_c, tot_l, tot_w, tot_c, "total");
    return 0;
}

// end