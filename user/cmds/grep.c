// grep.c
// last updated: 27/12/2026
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
static bool is_re_atom(const char *p, char ch, bool is_nocase, int *out_step)
{
    if (ch == '\0')
        return false;
    if (p[0] == '.')
    {
        *out_step = 1;
        return true;
    }
    if (p[0] == '\\' && p[1])
    {
        *out_step = 2;
        char c = p[1];
        if (is_nocase)
            return tolower((u8)c) == tolower((u8)ch);
        return c == ch;
    }
    if (p[0] == '[')
    {
        int i = 1;
        bool is_neg = false;
        if (p[i] == '^')
        {
            is_neg = true;
            i++;
        }
        bool is_hit = false;
        u8 uc = is_nocase ? (u8)tolower((u8)ch) : (u8)ch;
        if (p[i] == ']')
        {
            if (uc == (u8)']')
                is_hit = true;
            i++;
        }
        while (p[i] && p[i] != ']')
        {
            if (p[i] == '[' && p[i + 1] == ':')
            {
                const char *e = strstr(p + i + 2, ":]");
                if (e)
                {
                    char cls[16];
                    usize cl = (usize)(e - (p + i + 2));
                    if (cl >= sizeof(cls))
                        cl = sizeof(cls) - 1;
                    memcpy(cls, p + i + 2, cl);
                    cls[cl] = '\0';
                    if (strcmp(cls, "space") == 0 && isspace((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "digit") == 0 && isdigit((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "alpha") == 0 && isalpha((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "alnum") == 0 && isalnum((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "lower") == 0 && islower((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "upper") == 0 && isupper((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "blank") == 0 && (ch == ' ' || ch == '\t'))
                        is_hit = true;
                    i = (int)((e + 2) - p);
                    continue;
                }
            }
            u8 lo = is_nocase ? (u8)tolower((u8)p[i]) : (u8)p[i];
            if (p[i + 1] == '-' && p[i + 2] && p[i + 2] != ']')
            {
                u8 hi = is_nocase ? (u8)tolower((u8)p[i + 2]) : (u8)p[i + 2];
                if (uc >= lo && uc <= hi)
                    is_hit = true;
                i += 3;
            }
            else
            {
                if (uc == lo)
                    is_hit = true;
                i++;
            }
        }
        if (p[i] == ']')
        {
            *out_step = i + 1;
            return is_neg ? !is_hit : is_hit;
        }
    }
    *out_step = 1;
    if (is_nocase)
        return tolower((u8)p[0]) == tolower((u8)ch);
    return p[0] == ch;
}
static int grp_re_atom_len(const char *p)
{
    if (p[0] == '\\' && p[1])
        return 2;
    if (p[0] == '[')
    {
        int i = 1;
        if (p[i] == '^')
            i++;
        if (p[i] == ']')
            i++;
        while (p[i] && p[i] != ']')
        {
            if (p[i] == '[' && p[i + 1] == ':')
            {
                const char *e = strstr(p + i + 2, ":]");
                if (e)
                {
                    i = (int)((e + 2) - p);
                    continue;
                }
            }
            i++;
        }
        if (p[i] == ']')
            return i + 1;
    }
    return 1;
}
#define GREP_RE_MAX_STEPS 2000000U
static const char *grp_re_here(const char *pat, const char *s, bool is_nocase, bool is_ere, u32 *steps)
{
    if (*steps >= GREP_RE_MAX_STEPS)
        return NULL;
    (*steps)++;
    if (pat[0] == '\0')
        return s;
    if (pat[0] == '$' && pat[1] == '\0')
        return (*s == '\0') ? s : NULL;
    if (is_ere && (pat[0] == '(' || pat[0] == ')'))
        return grp_re_here(pat + 1, s, is_nocase, is_ere, steps);
    if (!is_ere && pat[0] == '\\' && (pat[1] == '(' || pat[1] == ')'))
        return grp_re_here(pat + 2, s, is_nocase, is_ere, steps);
    int alen = grp_re_atom_len(pat);
    char q = pat[alen];
    bool is_q = (q == '*') || (is_ere && (q == '+' || q == '?'));
    bool is_bq = (!is_ere && pat[alen] == '\\' && (pat[alen + 1] == '+' || pat[alen + 1] == '?'));
    if (is_q || is_bq)
    {
        char kind = is_q ? q : pat[alen + 1];
        const char *rest = pat + alen + (is_q ? 1 : 2);
        if (kind == '?')
        {
            int st = 0;
            if (*s && is_re_atom(pat, *s, is_nocase, &st))
            {
                const char *r = grp_re_here(rest, s + 1, is_nocase, is_ere, steps);
                if (r)
                    return r;
            }
            return grp_re_here(rest, s, is_nocase, is_ere, steps);
        }
        int min_cnt = (kind == '+') ? 1 : 0;
        const char *cur = s;
        int cnt = 0;
        int st = 0;
        while (*cur && is_re_atom(pat, *cur, is_nocase, &st))
        {
            cur++;
            cnt++;
        }
        while (cnt >= min_cnt && *steps < GREP_RE_MAX_STEPS)
        {
            const char *r = grp_re_here(rest, cur, is_nocase, is_ere, steps);
            if (r)
                return r;
            if (cnt == 0)
                break;
            cur--;
            cnt--;
        }
        return NULL;
    }
    int step = 0;
    if (!*s || !is_re_atom(pat, *s, is_nocase, &step))
        return NULL;
    return grp_re_here(pat + step, s + 1, is_nocase, is_ere, steps);
}
static char *grp_re_branch(const char *pat, const char *line, bool is_nocase, bool is_ere, int *out_len)
{
    u32 steps = 0;
    if (pat[0] == '^')
    {
        const char *end = grp_re_here(pat + 1, line, is_nocase, is_ere, &steps);
        if (end)
        {
            *out_len = (int)(end - line);
            return (char *)line;
        }
        return NULL;
    }
    for (const char *s = line; steps < GREP_RE_MAX_STEPS; s++)
    {
        const char *end = grp_re_here(pat, s, is_nocase, is_ere, &steps);
        if (end)
        {
            *out_len = (int)(end - s);
            return (char *)s;
        }
        if (*s == '\0')
            break;
    }
    return NULL;
}
static char *grp_re_match(const char *pat, const char *line, bool is_nocase, bool is_ere, int *out_len)
{
    const char *p = pat;
    char branch[4096];
    for (;;)
    {
        usize bi = 0;
        bool is_in_cls = false;
        while (*p)
        {
            if (!is_in_cls && *p == '\\' && p[1])
            {
                if (!is_ere && p[1] == '|')
                {
                    p += 2;
                    break;
                }
                if (bi + 2 < sizeof(branch))
                {
                    branch[bi++] = *p++;
                    branch[bi++] = *p++;
                }
                else
                    p += 2;
                continue;
            }
            if (*p == '[' && !is_in_cls)
                is_in_cls = true;
            else if (*p == ']' && is_in_cls)
                is_in_cls = false;
            else if (!is_in_cls && is_ere && *p == '|')
            {
                p++;
                break;
            }
            if (bi + 1 < sizeof(branch))
                branch[bi++] = *p;
            p++;
        }
        branch[bi] = '\0';
        char *m = grp_re_branch(branch, line, is_nocase, is_ere, out_len);
        if (m)
            return m;
        if (*p == '\0')
            break;
    }
    return NULL;
}
static bool is_grep_word_char(char c)
{
    u8 ch = (u8)c;
    return isalnum(ch) || ch == '_';
}
static char *grp_match_one(const char *line, const char *term, bool is_nocase, bool is_fixed, bool is_ere, bool is_word, int *out_len)
{
    const char *cur = line;
    for (;;)
    {
        char *m = NULL;
        int ml = 0;
        if (is_fixed)
        {
            m = is_nocase ? grp_casestr(cur, term) : strstr(cur, term);
            if (m)
                ml = (int)strlen(term);
        }
        else
            m = grp_re_match(term, cur, is_nocase, is_ere, &ml);
        if (!m)
            return NULL;
        if (!is_word)
        {
            *out_len = ml;
            return m;
        }
        bool is_left_ok = (m == line) || !is_grep_word_char(m[-1]);
        bool is_right_ok = (m[ml] == '\0') || !is_grep_word_char(m[ml]);
        if (is_left_ok && is_right_ok)
        {
            *out_len = ml;
            return m;
        }
        if (*m == '\0')
            return NULL;
        cur = m + 1;
    }
}
struct grep_ctx_line
{
    char *text_;
    int line_num_;
};
static void print_grep_prefix(const char *filename, int line_num, char sep, bool should_show_fn, bool should_show_ln, bool is_color)
{
    if (should_show_fn && filename)
        printf(is_color ? "\033[35m%s\033[0m%c" : "%s%c", filename, sep);
    if (should_show_ln)
        printf(is_color ? "\033[36m%d%c\033[0m" : "%d%c", line_num, sep);
}
static int grep_fd(int fd, const char *filename, const char *const *terms, int num_terms, bool is_nocase, bool is_fixed, bool is_ere, bool is_word, bool should_show_ln, bool is_invert, bool is_count_only, bool is_quiet, bool is_files_only, bool is_only_match, bool should_show_fn, int before_ctx, int after_ctx)
{
    FILE *fp = (fd == 0) ? stdin : fdopen(fd, "r");
    if (!fp)
        return 0;
    bool is_color = (isatty(1) != 0);
    struct grep_ctx_line *ring = NULL;
    int ring_head = 0;
    int ring_cnt = 0;
    if (before_ctx > 0 && !is_count_only && !is_quiet && !is_files_only)
        ring = (struct grep_ctx_line *)calloc((usize)before_ctx, sizeof(*ring));
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    int line_num = 1;
    int matches_found = 0;
    int after_rem = 0;
    int last_printed_ln = 0;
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
            char *m = grp_match_one(line, terms[t], is_nocase, is_fixed, is_ere, is_word, &match_len);
            if (m)
            {
                match = m;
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
            if (!is_count_only && ring && ring_cnt > 0)
            {
                int first_idx = (ring_head - ring_cnt + before_ctx) % before_ctx;
                if (last_printed_ln > 0 && ring[first_idx].line_num_ > last_printed_ln + 1)
                    printf("--\n");
                for (int r = 0; r < ring_cnt; r++)
                {
                    int idx = (first_idx + r) % before_ctx;
                    if (ring[idx].text_ && ring[idx].line_num_ > last_printed_ln)
                    {
                        print_grep_prefix(filename, ring[idx].line_num_, '-', should_show_fn, should_show_ln, is_color);
                        printf("%s\n", ring[idx].text_);
                        last_printed_ln = ring[idx].line_num_;
                    }
                    free(ring[idx].text_);
                    ring[idx].text_ = NULL;
                }
                ring_cnt = 0;
            }
            else if (!is_count_only && (before_ctx > 0 || after_ctx > 0) &&
                     last_printed_ln > 0 && line_num > last_printed_ln + 1)
            {
                printf("--\n");
            }
            if (!is_count_only && is_only_match && !is_invert)
            {
                const char *cur = line;
                while (*cur)
                {
                    char *bm = NULL;
                    int blen = 0;
                    for (int t = 0; t < num_terms; t++)
                    {
                        int ml = 0;
                        char *m = grp_match_one(cur, terms[t], is_nocase, is_fixed, is_ere, is_word, &ml);
                        if (m && (!bm || m < bm))
                        {
                            bm = m;
                            blen = ml;
                        }
                    }
                    if (!bm)
                        break;
                    if (blen > 0)
                    {
                        print_grep_prefix(filename, line_num, ':', should_show_fn, should_show_ln, is_color);
                        fwrite(bm, 1, (usize)blen, stdout);
                        putchar('\n');
                        cur = bm + blen;
                    }
                    else
                        cur = bm + 1;
                }
                last_printed_ln = line_num;
            }
            else if (!is_count_only)
            {
                print_grep_prefix(filename, line_num, ':', should_show_fn, should_show_ln, is_color);
                if (is_color && !is_invert && match && match_len > 0)
                {
                    fwrite(line, 1, (usize)(match - line), stdout);
                    printf("\033[31m");
                    fwrite(match, 1, (usize)match_len, stdout);
                    printf("\033[0m%s\n", match + match_len);
                }
                else
                    printf("%s\n", line);
                last_printed_ln = line_num;
            }
            after_rem = after_ctx;
        }
        else if (!is_count_only && !is_quiet && !is_files_only)
        {
            if (after_rem > 0)
            {
                print_grep_prefix(filename, line_num, '-', should_show_fn, should_show_ln, is_color);
                printf("%s\n", line);
                last_printed_ln = line_num;
                after_rem--;
            }
            else if (ring)
            {
                free(ring[ring_head].text_);
                ring[ring_head].text_ = strdup(line);
                ring[ring_head].line_num_ = line_num;
                ring_head = (ring_head + 1) % before_ctx;
                if (ring_cnt < before_ctx)
                    ring_cnt++;
            }
        }
        line_num++;
    }
    if (ring)
    {
        for (int i = 0; i < before_ctx; i++)
            free(ring[i].text_);
        free(ring);
    }
    free(line);
    if (fd != 0)
        fclose(fp);
    return matches_found;
}
struct grep_cfg
{
    const char *const *terms_;
    int num_terms_;
    bool is_nocase_;
    bool is_fixed_;
    bool is_ere_;
    bool is_word_;
    bool should_show_ln_;
    bool is_invert_;
    bool is_count_only_;
    bool is_quiet_;
    bool is_files_only_;
    bool is_only_match_;
    bool is_recursive_;
    bool is_suppress_;
    bool should_show_fn_;
    int before_ctx_;
    int after_ctx_;
};
static struct cmd_dir_guard grep_guard__;
static int grep_path(const char *path, const struct grep_cfg *cfg, bool is_root, bool *out_had_err)
{
    struct stat st;
    int sres = is_root ? stat(path, &st) : lstat(path, &st);
    if (sres != 0)
    {
        if (!cfg->is_quiet_ && !cfg->is_suppress_)
            cmd__err_errno_line("grep", errno, "cannot open '%s'", path);
        *out_had_err = true;
        return 0;
    }
    if (!is_root && S_ISLNK(st.st_mode))
        return 0;
    if (st.is_dir || S_ISDIR(st.st_mode))
    {
        if (!cfg->is_recursive_)
        {
            if (!cfg->is_quiet_ && !cfg->is_suppress_)
                cmd__err_errno_line("grep", EISDIR, "'%s'", path);
            *out_had_err = true;
            return 0;
        }
        if (!cmd__walk_enter(&grep_guard__, path, is_root))
            return 0;
        int cnt = 0;
        struct tin_dirent *ents = cmd__alloc_readdir("grep", path, 256, &cnt, NULL);
        int total = 0;
        if (ents)
        {
            char child[PATH_MAX];
            for (int i = 0; i < cnt; i++)
            {
                if (strcmp(ents[i].name, ".") == 0 || strcmp(ents[i].name, "..") == 0)
                    continue;
                cmd__join_path(child, sizeof(child), path, ents[i].name);
                total += grep_path(child, cfg, false, out_had_err);
                if (cfg->is_quiet_ && total > 0)
                    break;
            }
            free(ents);
        }
        cmd__walk_leave(&grep_guard__);
        return total;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        if (!cfg->is_quiet_ && !cfg->is_suppress_)
            cmd__err_errno_line("grep", errno, "cannot open '%s'", path);
        *out_had_err = true;
        return 0;
    }
    int m = grep_fd(fd, path, cfg->terms_, cfg->num_terms_, cfg->is_nocase_, cfg->is_fixed_, cfg->is_ere_, cfg->is_word_, cfg->should_show_ln_, cfg->is_invert_, cfg->is_count_only_, cfg->is_quiet_, cfg->is_files_only_, cfg->is_only_match_, cfg->should_show_fn_, cfg->before_ctx_, cfg->after_ctx_);
    if (cfg->is_count_only_ && !cfg->is_quiet_ && !cfg->is_files_only_)
    {
        if (cfg->should_show_fn_)
            printf("%s:", path);
        printf("%d\n", m);
    }
    return m;
}
int main(int argc, char **argv)
{
    bool is_nocase = false;
    bool is_fixed = false;
    bool is_ere = false;
    bool is_word = false;
    bool show_line_num = false;
    bool is_invert = false;
    bool is_count_only = false;
    bool is_quiet = false;
    bool is_files_only = false;
    bool is_only_match = false;
    bool is_recursive = false;
    bool is_suppress = false;
    int force_filename = 0;
    int before_ctx = 0;
    int after_ctx = 0;
    bool end_opts = false;
    usize arg_cap = (usize)(argc > 1 ? argc : 1);
    const char **terms = (const char **)malloc(sizeof(char *) * arg_cap);
    const char **filenames = (const char **)malloc(sizeof(char *) * arg_cap);
    if (!terms || !filenames)
    {
        free(terms);
        free(filenames);
        return 2;
    }
    int num_terms = 0;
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
            if (strcmp(argv[i], "--help") == 0)
            {
                static const char *const usage[] = {"grep [options] <pattern> [files...]"};
                static const struct cmd_opt_doc opts[] = {
                    {"-i", "ignore case distinctions in pattern"},
                    {"-n", "prefix each output line with 1-based line number"},
                    {"-v", "invert match to select non-matching lines"},
                    {"-c", "print only count of matching lines per file"},
                    {"-q", "quiet; exit immediately with 0 if any match is found"},
                    {"-l", "print only names of files with selected lines"},
                    {"-o", "print only matching non-empty parts of each line"},
                    {"-w", "match only whole words"},
                    {"-A <num>", "print num lines of trailing context"},
                    {"-B <num>", "print num lines of leading context"},
                    {"-C <num>", "print num lines of output context"},
                    {"-r, -R", "recursively search directories"},
                    {"-h, -H", "suppress or force filename prefix"},
                    {"-e <pat>", "use pattern for matching"},
                    {"--help", "display this help and exit"}};
                static const struct cmd_help_spec spec = {"grep", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
                cmd__print_help(&spec);
                return 0;
            }
            if (strcmp(argv[i], "-e") == 0 && i + 1 < argc)
            {
                terms[num_terms++] = argv[++i];
                continue;
            }
            if ((strcmp(argv[i], "-A") == 0 || strcmp(argv[i], "-B") == 0 || strcmp(argv[i], "-C") == 0) && i + 1 < argc)
            {
                int val = atoi(argv[++i]);
                if (val < 0)
                    val = 0;
                if (val > 4096)
                    val = 4096;
                if (argv[i - 1][1] == 'A' || argv[i - 1][1] == 'C')
                    after_ctx = val;
                if (argv[i - 1][1] == 'B' || argv[i - 1][1] == 'C')
                    before_ctx = val;
                continue;
            }
            if (argv[i][0] == '-' && argv[i][1] != '\0' && argv[i][1] != '-')
            {
                bool ok = true;
                for (int j = 1; argv[i][j]; j++)
                {
                    char c = argv[i][j];
                    if (c == 'i' || c == 'n' || c == 'v' || c == 'c' || c == 'q' || c == 'l' || c == 'o' || c == 'r' || c == 'R' || c == 'h' || c == 'H' || c == 'F' || c == 'E' || c == 's' || c == 'a' || c == 'w')
                        continue;
                    if (c == 'e' || c == 'A' || c == 'B' || c == 'C')
                        break;
                    ok = false;
                    break;
                }
                if (!ok)
                {
                    cmd__err("grep", "invalid option '%s'", argv[i]);
                    free(terms);
                    free(filenames);
                    return 2;
                }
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
                    else if (c == 'o')
                        is_only_match = true;
                    else if (c == 'w')
                        is_word = true;
                    else if (c == 'r' || c == 'R')
                        is_recursive = true;
                    else if (c == 's')
                        is_suppress = true;
                    else if (c == 'h')
                        force_filename = -1;
                    else if (c == 'H')
                        force_filename = 1;
                    else if (c == 'F')
                        is_fixed = true;
                    else if (c == 'E')
                        is_ere = true;
                    else if (c == 'e')
                    {
                        if (argv[i][j + 1])
                            terms[num_terms++] = &argv[i][j + 1];
                        else if (i + 1 < argc)
                            terms[num_terms++] = argv[++i];
                        break;
                    }
                    else if (c == 'A' || c == 'B' || c == 'C')
                    {
                        const char *num_s = argv[i][j + 1] ? &argv[i][j + 1] : ((i + 1 < argc) ? argv[++i] : "0");
                        int val = atoi(num_s);
                        if (val < 0)
                            val = 0;
                        if (val > 4096)
                            val = 4096;
                        if (c == 'A' || c == 'C')
                            after_ctx = val;
                        if (c == 'B' || c == 'C')
                            before_ctx = val;
                        break;
                    }
                }
                continue;
            }
        }
        if (num_terms == 0)
            terms[num_terms++] = argv[i];
        else
            filenames[num_files++] = argv[i];
    }
    if (num_terms == 0)
    {
        cmd__usage_err("grep", "missing pattern operand");
        return 2;
    }
    int total_matches = 0;
    bool had_err = false;
    if (num_files == 0 && is_recursive)
        filenames[num_files++] = ".";
    if (num_files == 0)
    {
        total_matches = grep_fd(0, NULL, terms, num_terms, is_nocase, is_fixed, is_ere, is_word, show_line_num, is_invert, is_count_only, is_quiet, is_files_only, is_only_match, false, before_ctx, after_ctx);
        if (is_count_only && !is_quiet && !is_files_only)
            printf("%d\n", total_matches);
    }
    else
    {
        bool show_fn = (force_filename > 0) || (force_filename == 0 && (num_files > 1 || is_recursive));
        struct grep_cfg cfg = {terms, num_terms, is_nocase, is_fixed, is_ere, is_word, show_line_num, is_invert, is_count_only, is_quiet, is_files_only, is_only_match, is_recursive, is_suppress, show_fn, before_ctx, after_ctx};
        cmd__walk_init(&grep_guard__);
        for (int i = 0; i < num_files; i++)
        {
            total_matches += grep_path(filenames[i], &cfg, true, &had_err);
            if (is_quiet && total_matches > 0)
                return 0;
        }
    }
    if (total_matches > 0)
        return 0;
    return had_err ? 2 : 1;
}

// end