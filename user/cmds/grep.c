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
static int grep_fd(int fd, const char *filename, const char *const *terms, int num_terms, bool is_nocase, bool show_line_num, bool is_invert, bool is_count_only, bool is_quiet, bool is_files_only, bool show_filename)
{
    FILE *fp = (fd == 0) ? stdin : fdopen(fd, "r");
    if (!fp)
        return 0;
    bool use_color = (isatty(1) != 0);
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    int line_num = 1;
    int matches_found = 0;
    while ((len = getline(&line, &cap, fp)) > 0)
    {
        if (len > 0 && line[len - 1] == '\n')
            line[--len] = '\0';
        if (len > 0 && line[len - 1] == '\r')
            line[--len] = '\0';
        char *match = NULL;
        int match_len = 0;
        for (int t = 0; t < num_terms; t++)
        {
            char *m = is_nocase ? grp_casestr(line, terms[t]) : strstr(line, terms[t]);
            if (m)
            {
                match = m;
                match_len = (int)strlen(terms[t]);
                break;
            }
        }
        bool is_match = (match != NULL);
        if (is_invert)
            is_match = !is_match;
        if (is_match)
        {
            matches_found++;
            if (is_quiet)
                break;
            if (is_files_only)
            {
                printf("%s\n", filename ? filename : "(standard input)");
                break;
            }
            if (!is_count_only)
            {
                if (show_filename && filename)
                    printf(use_color ? "\033[35m%s\033[0m:" : "%s:", filename);
                if (show_line_num)
                    printf(use_color ? "\033[36m%d:\033[0m" : "%d:", line_num);
                if (use_color && !is_invert && match && match_len > 0)
                {
                    fwrite(line, 1, (usize)(match - line), stdout);
                    printf("\033[31m");
                    fwrite(match, 1, (usize)match_len, stdout);
                    printf("\033[0m%s\n", match + match_len);
                }
                else
                    printf("%s\n", line);
            }
        }
        line_num++;
    }
    free(line);
    if (fd != 0)
        fclose(fp);
    return matches_found;
}
int main(int argc, char **argv)
{
    bool is_nocase = false;
    bool show_line_num = false;
    bool is_invert = false;
    bool is_count_only = false;
    bool is_quiet = false;
    bool is_files_only = false;
    int force_filename = 0;
    bool end_opts = false;
    const char *terms[64];
    int num_terms = 0;
    const char *filenames[256];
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
            if (strcmp(argv[i], "/i") == 0 || strcmp(argv[i], "/I") == 0)
            {
                is_nocase = true;
                continue;
            }
            if (strcmp(argv[i], "/n") == 0 || strcmp(argv[i], "/N") == 0)
            {
                show_line_num = true;
                continue;
            }
            if (strcmp(argv[i], "/v") == 0 || strcmp(argv[i], "/V") == 0)
            {
                is_invert = true;
                continue;
            }
            if (strcmp(argv[i], "/c") == 0 || strcmp(argv[i], "/C") == 0)
            {
                is_count_only = true;
                continue;
            }
            if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "/h") == 0)
            {
                static const char *const usage[] = {"grep [options] <pattern> [files...]"};
                static const struct cmd_opt_doc opts[] = {
                    {"-i, /i", "ignore case distinctions in pattern"},
                    {"-n, /n", "prefix each output line with 1-based line number"},
                    {"-v, /v", "invert match to select non-matching lines"},
                    {"-c, /c", "print only count of matching lines per file"},
                    {"-q", "quiet; exit immediately with 0 if any match is found"},
                    {"-l", "print only names of files with selected lines"},
                    {"-h, -H", "suppress or force filename prefix"},
                    {"-e <pat>", "use pattern for matching"},
                    {"--help, /?", "display this help and exit"}};
                static const struct cmd_help_spec spec = {"grep", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
                cmd__print_help(&spec);
                return 0;
            }
            if (strcmp(argv[i], "-e") == 0 && i + 1 < argc)
            {
                if (num_terms < 64)
                    terms[num_terms++] = argv[++i];
                continue;
            }
            if (argv[i][0] == '-' && argv[i][1] != '\0' && argv[i][1] != '-')
            {
                bool ok = true;
                for (int j = 1; argv[i][j]; j++)
                {
                    char c = argv[i][j];
                    if (c == 'i' || c == 'n' || c == 'v' || c == 'c' || c == 'q' || c == 'l' ||
                        c == 'h' || c == 'H' || c == 'F' || c == 'E' || c == 's' || c == 'a')
                        continue;
                    if (c == 'e')
                        break;
                    ok = false;
                    break;
                }
                if (ok)
                {
                    for (int j = 1; argv[i][j]; j++)
                    {
                        char c = argv[i][j];
                        if (c == 'i')
                            is_nocase = true;
                        else if (c == 'n')
                            show_line_num = true;
                        else if (c == 'v')
                            is_invert = true;
                        else if (c == 'c')
                            is_count_only = true;
                        else if (c == 'q')
                            is_quiet = true;
                        else if (c == 'l')
                            is_files_only = true;
                        else if (c == 'h')
                            force_filename = -1;
                        else if (c == 'H')
                            force_filename = 1;
                        else if (c == 'e')
                        {
                            if (argv[i][j + 1])
                            {
                                if (num_terms < 64)
                                    terms[num_terms++] = &argv[i][j + 1];
                            }
                            else if (i + 1 < argc)
                            {
                                if (num_terms < 64)
                                    terms[num_terms++] = argv[++i];
                            }
                            break;
                        }
                    }
                    continue;
                }
            }
        }
        if (num_terms == 0)
            terms[num_terms++] = argv[i];
        else if (num_files < 256)
            filenames[num_files++] = argv[i];
    }
    if (num_terms == 0)
    {
        cmd__usage_err("grep", "missing pattern operand");
        return 2;
    }
    int total_matches = 0;
    bool had_err = false;
    if (num_files == 0)
    {
        total_matches = grep_fd(0, NULL, terms, num_terms, is_nocase, show_line_num, is_invert, is_count_only, is_quiet, is_files_only, false);
        if (is_count_only && !is_quiet && !is_files_only)
            printf("%d\n", total_matches);
    }
    else
    {
        bool show_fn = (force_filename > 0) || (force_filename == 0 && num_files > 1);
        for (int i = 0; i < num_files; i++)
        {
            int fd = open(filenames[i], O_RDONLY);
            if (fd < 0)
            {
                if (!is_quiet)
                    cmd__err_errno_line("grep", errno, "cannot open '%s'", filenames[i]);
                had_err = true;
                continue;
            }
            struct stat st;
            if (fstat(fd, &st) == 0 && (st.is_dir || S_ISDIR(st.st_mode)))
            {
                if (!is_quiet)
                    cmd__err_errno_line("grep", EISDIR, "'%s'", filenames[i]);
                had_err = true;
                close(fd);
                continue;
            }
            int m = grep_fd(fd, filenames[i], terms, num_terms, is_nocase, show_line_num, is_invert, is_count_only, is_quiet, is_files_only, show_fn);
            total_matches += m;
            if (is_count_only && !is_quiet && !is_files_only)
            {
                if (show_fn)
                    printf("%s:", filenames[i]);
                printf("%d\n", m);
            }
            if (is_quiet && total_matches > 0)
                return 0;
        }
    }
    if (total_matches > 0)
        return 0;
    return had_err ? 2 : 1;
}

// end