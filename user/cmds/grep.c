// grep.c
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
        cmd__err("grep", "out of memory");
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
                cmd__info("grep", "binary file '%s' matches", filename);
            else
                cmd__err("grep", "binary file detected");
            free(buf);
            return 0;
        }
    }
    bool use_color = (isatty(1) != 0);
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
                    printf(use_color ? "\033[35m%s\033[0m:" : "%s:", filename);
                if (show_line_num)
                    printf(use_color ? "\033[36m%4d:\033[0m " : "%4d: ", line_num);
                if (use_color && !is_invert && match && term_len > 0)
                {
                    fwrite(line, 1, (usize)(match - line), stdout);
                    printf("\033[31m");
                    fwrite(match, 1, (usize)term_len, stdout);
                    printf("\033[0m%s\n", match + term_len);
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
        if (strcmp(argv[i], "/i") == 0 || strcmp(argv[i], "/I") == 0)
            is_nocase = true;
        else if (strcmp(argv[i], "/n") == 0 || strcmp(argv[i], "/N") == 0)
            show_line_num = true;
        else if (strcmp(argv[i], "/v") == 0 || strcmp(argv[i], "/V") == 0)
            is_invert = true;
        else if (strcmp(argv[i], "/c") == 0 || strcmp(argv[i], "/C") == 0)
            is_count_only = true;
        else if (is_help_flag(argv[i]))
        {
            static const char *const usage[] = {"grep [options] <pattern> [files...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-i, /i", "ignore case distinctions in pattern"},
                {"-n, /n", "prefix each output line with 1-based line number"},
                {"-v, /v", "invert match to select non-matching lines"},
                {"-c, /c", "print only count of matching lines per file"},
                {"-h, --help, /?, /h", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"grep", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            return 0;
        }
        else if (argv[i][0] == '-' && argv[i][1] != '\0' && argv[i][1] != '-')
        {
            bool nc = is_nocase, ln = show_line_num, inv = is_invert, cnt = is_count_only, ok = true;
            for (int j = 1; argv[i][j]; j++)
            {
                if (argv[i][j] == 'i')
                    nc = true;
                else if (argv[i][j] == 'n')
                    ln = true;
                else if (argv[i][j] == 'v')
                    inv = true;
                else if (argv[i][j] == 'c')
                    cnt = true;
                else
                {
                    ok = false;
                    break;
                }
            }
            if (ok)
            {
                is_nocase = nc;
                show_line_num = ln;
                is_invert = inv;
                is_count_only = cnt;
            }
            else if (!term)
                term = argv[i];
            else if (num_files < 128)
                filenames[num_files++] = argv[i];
        }
        else if (!term)
            term = argv[i];
        else if (num_files < 128)
            filenames[num_files++] = argv[i];
    }
    if (!term)
    {
        cmd__usage_err("grep", "missing pattern operand");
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
        bool had_err = false;
        for (int i = 0; i < num_files; i++)
        {
            int fd = open(filenames[i], O_RDONLY);
            if (fd < 0)
            {
                cmd__err_errno_line("grep", errno, "cannot open '%s'", filenames[i]);
                had_err = true;
                continue;
            }
            struct stat st;
            if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
            {
                cmd__err_errno_line("grep", EISDIR, "'%s'", filenames[i]);
                had_err = true;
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
        if (had_err && (is_count_only || total_matches > 0))
            fprintf(stderr, "\n");
    }
    if (!is_count_only && total_matches == 0)
        cmd__err("grep", "no matches found for '%s'", term);
    return (total_matches > 0) ? 0 : 1;
}

// end