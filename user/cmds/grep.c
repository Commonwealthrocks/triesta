// grep.c
// last updated: 17/11/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#define O_RDONLY 0x0000
static char *grp_casestr(const char *haystack, const char *needle)
{
    if (!*needle)
        return (char *)haystack;
    usize nlen = strlen(needle);
    for (; *haystack; haystack++)
    {
        if (tolower((u8)*haystack) == tolower((u8)*needle))
        {
            usize i;
            for (i = 1; i < nlen; i++)
            {
                if (!haystack[i] || tolower((u8)haystack[i]) != tolower((u8)needle[i]))
                    break;
            }
            if (i == nlen)
                return (char *)haystack;
        }
    }
    return NULL;
}
static int grep_fd(int fd, const char *filename, const char *term, bool is_nocase, bool show_line_num, bool is_invert, bool is_count_only, bool show_filename)
{
    char *buf = (char *)malloc(32768);
    if (!buf)
    {
        printf("\033[31mgrep:\033[0m out of memory.\n\n");
        return 0;
    }
    int total_bytes = 0;
    while (total_bytes < 32767)
    {
        int bytes = read(fd, buf + total_bytes, 32767 - total_bytes);
        if (bytes <= 0)
            break;
        total_bytes += bytes;
    }
    buf[total_bytes] = '\0';
    for (int i = 0; i < total_bytes; i++)
    {
        if (buf[i] == '\0')
        {
            if (filename)
                printf("\033[31mBinary file %s matches\033[0m\n", filename);
            else
                printf("\033[31mError:\033[0m binary file detected.\n\n");
            free(buf);
            return 0;
        }
    }
    char *line = buf;
    int line_num = 1;
    int term_len = (int)strlen(term);
    int matches_found = 0;
    while (*line)
    {
        char *next_line = line;
        while (*next_line && *next_line != '\n')
            next_line++;
        if (*next_line == '\n')
        {
            *next_line = '\0';
            next_line++;
        }
        char *match = is_nocase ? grp_casestr(line, term) : strstr(line, term);
        bool is_match = (match != NULL);
        if (is_invert)
            is_match = !is_match;
        if (is_match)
        {
            matches_found++;
            if (!is_count_only)
            {
                if (show_filename && filename)
                    printf("\033[35m%s\033[0m:", filename);
                if (show_line_num)
                    printf("\033[36m%4d:\033[0m ", line_num);
                if (!is_invert && match)
                {
                    char saved = *match;
                    *match = '\0';
                    printf("%s", line);
                    *match = saved;
                    line = match;
                    char match_slice[256];
                    if (term_len < 255)
                    {
                        strncpy(match_slice, line, (usize)term_len);
                        match_slice[term_len] = '\0';
                        printf("\033[31m%s\033[0m", match_slice);
                    }
                    else
                        printf("\033[31m%s\033[0m", term);
                    line += term_len;
                    printf("%s\n", line);
                }
                else
                    printf("%s\n", line);
            }
        }
        line = next_line;
        line_num++;
    }
    free(buf);
    return matches_found;
}
int main(int argc, char **argv)
{
    bool is_nocase = false;
    bool show_line_num = true;
    bool is_invert = false;
    bool is_count_only = false;
    const char *term = NULL;
    const char *filenames[128];
    int num_files = 0;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-i") == 0 || strcmp(argv[i], "/i") == 0 || strcmp(argv[i], "/I") == 0)
            is_nocase = true;
        else if (strcmp(argv[i], "-n") == 0 || strcmp(argv[i], "/n") == 0 || strcmp(argv[i], "/N") == 0)
            show_line_num = true;
        else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "/v") == 0 || strcmp(argv[i], "/V") == 0)
            is_invert = true;
        else if (strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "/c") == 0 || strcmp(argv[i], "/C") == 0)
            is_count_only = true;
        else if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/h") == 0)
        {
            printf("usage: grep [options] <pattern> [files...]\n\n");
            printf("Options:\n");
            printf("  -i, /i          Ignore case distinctions in pattern\n");
            printf("  -n, /n          Prefix each output line with 1-based line number\n");
            printf("  -v, /v          Invert match: select non-matching lines\n");
            printf("  -c, /c          Print only count of matching lines per file\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
        else if (!term)
            term = argv[i];
        else if (num_files < 128)
            filenames[num_files++] = argv[i];
    }
    if (!term)
    {
        printf("Usage: grep [-i | /i] [-n | /n] [-v | /v] [-c | /c] <term> [files...]\n");
        printf("print lines matching a pattern from file(s) or standard input.\n\n");
        return 1;
    }
    int total_matches = 0;
    if (num_files == 0)
    {
        total_matches = grep_fd(0, NULL, term, is_nocase, show_line_num, is_invert, is_count_only, false);
        if (is_count_only)
            printf("%d\n", total_matches);
    }
    else
    {
        for (int i = 0; i < num_files; i++)
        {
            int fd = open(filenames[i], O_RDONLY);
            if (fd < 0)
            {
                printf("\033[31mgrep:\033[0m cannot open '%s': %s.\n\n", filenames[i], strerror(errno));
                continue;
            }
            struct stat st;
            if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
            {
                printf("\033[31mgrep:\033[0m '%s': %s.\n\n", filenames[i], strerror(EISDIR));
                close(fd);
                continue;
            }
            int m = grep_fd(fd, filenames[i], term, is_nocase, show_line_num, is_invert, is_count_only, num_files > 1);
            total_matches += m;
            close(fd);
            if (is_count_only)
            {
                if (num_files > 1)
                    printf("%s:", filenames[i]);
                printf("%d\n", m);
            }
        }
    }
    if (!is_count_only && total_matches == 0)
        printf("\033[31mgrep:\033[0m no matches found for '%s'.\n\n", term);
    return (total_matches > 0) ? 0 : 1;
}

// end