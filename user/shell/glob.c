// glob.c
// last updated: 27/12/2026
#include "shell.h"
#include <dirent.h>
static int cmp_glob_str(const void *a, const void *b)
{
    const char *const *sa = (const char *const *)a;
    const char *const *sb = (const char *const *)b;
    return strcmp(*sa, *sb);
}
static char glob_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}
static char glob_norm(char c)
{
    return c;
}
static bool is_glob_drive_prefix(const char *s, usize *out_len)
{
    if (!s || !s[0])
        return false;
    if (((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z')) && s[1] == ':')
    {
        *out_len = 2;
        return true;
    }
    if (s[0] == '_' && s[1] >= '2' && s[1] <= '9')
    {
        usize i = 1;
        while (s[i] >= '0' && s[i] <= '9' && i < 8)
            i++;
        if (((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z')) && s[i + 1] == ':')
        {
            *out_len = i + 2;
            return true;
        }
    }
    return false;
}
static bool glob__match_class(const char **pat_io, char ch)
{
    const char *p = *pat_io + 1;
    bool neg = false;
    if (*p == '!' || *p == '^')
    {
        neg = true;
        p++;
    }
    char lc = glob_norm(ch);
    bool matched = false;
    bool first = true;
    while (*p && (*p != ']' || first))
    {
        first = false;
        if (p[1] == '-' && p[2] && p[2] != ']')
        {
            char lo = glob_norm(p[0]);
            char hi = glob_norm(p[2]);
            if (lo > hi)
            {
                char t = lo;
                lo = hi;
                hi = t;
            }
            if ((u8)lc >= (u8)lo && (u8)lc <= (u8)hi)
                matched = true;
            p += 3;
        }
        else
        {
            if (lc == glob_norm(*p))
                matched = true;
            p++;
        }
    }
    if (*p != ']')
        return false;
    *pat_io = p + 1;
    return neg ? !matched : matched;
}
bool has_prefix_ci(const char *str, const char *prefix)
{
    while (*prefix)
    {
        if (glob_lower(*str++) != glob_lower(*prefix++))
            return false;
    }
    return true;
}
bool has_prefix(const char *str, const char *prefix)
{
    while (*prefix)
    {
        if (*prefix++ != *str++)
            return false;
    }
    return true;
}
bool is_glob_match(const char *pat, const char *str)
{
    const char *star_p = NULL;
    const char *star_s = NULL;
    while (*str)
    {
        if (*pat == '*')
        {
            while (*pat == '*')
                pat++;
            if (!*pat)
                return true;
            star_p = pat;
            star_s = str;
            continue;
        }
        if (*pat == '?')
        {
            pat++;
            str++;
            continue;
        }
        if (*pat == '[')
        {
            const char *next_pat = pat;
            if (strchr(pat + 1, ']') != NULL)
            {
                if (glob__match_class(&next_pat, *str))
                {
                    pat = next_pat;
                    str++;
                    continue;
                }
                if (star_p)
                {
                    pat = star_p;
                    str = ++star_s;
                    continue;
                }
                return false;
            }
        }
        if (glob_norm(*pat) == glob_norm(*str))
        {
            pat++;
            str++;
            continue;
        }
        if (star_p)
        {
            pat = star_p;
            str = ++star_s;
            continue;
        }
        return false;
    }
    while (*pat == '*')
        pat++;
    return *pat == '\0';
}
bool is_entry_glob_match(const char *pat, const char *name)
{
    if (strcmp(name, "lost+found") == 0)
        return false;
    if (name[0] == '.' && pat[0] != '.')
        return false;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
    {
        if (strcmp(pat, ".") != 0 && strcmp(pat, "..") != 0 &&
            strcmp(pat, ".*") != 0)
            return false;
    }
    return is_glob_match(pat, name);
}
static void glob__append_str(char *out_buf, int *out_pos, int max_out, const char *s)
{
    while (*s && *out_pos < max_out - 1)
        out_buf[(*out_pos)++] = *s++;
    out_buf[*out_pos] = '\0';
}
static void glob__expand_token(const char *token, char *out_buf, int *out_pos, int max_out)
{
    bool has_wildcard = false;
    for (const char *p = token; *p; p++)
    {
        if (*p == SHELL_CTL_ESC && p[1])
        {
            p++;
            continue;
        }
        if (*p == '\\' && (p[1] == '*' || p[1] == '?' || p[1] == '[' || p[1] == '\\'))
        {
            p++;
            continue;
        }
        if (*p == '*' || *p == '?' || (*p == '[' && strchr(p + 1, ']') != NULL))
        {
            has_wildcard = true;
            break;
        }
    }
    if (!has_wildcard)
    {
        glob__append_str(out_buf, out_pos, max_out, token);
        return;
    }
    int last_slash = -1;
    for (int i = 0; token[i]; i++)
    {
        if (is_shell_path_sep(token[i]))
            last_slash = i;
    }
    char *dir_path = (char *)malloc(PATH_MAX);
    char *pattern = (char *)malloc(PATH_MAX);
    char *prefix = (char *)malloc(PATH_MAX);
    char *full = (char *)malloc(PATH_MAX);
    if (!dir_path || !pattern || !prefix || !full)
    {
        free(dir_path);
        free(pattern);
        free(prefix);
        free(full);
        glob__append_str(out_buf, out_pos, max_out, token);
        return;
    }
    if (last_slash == -1)
    {
        usize dlen = 0;
        if (is_glob_drive_prefix(token, &dlen) && dlen + 2 < PATH_MAX)
        {
            memcpy(dir_path, token, dlen);
            dir_path[dlen] = '/';
            dir_path[dlen + 1] = '\0';
            memcpy(prefix, token, dlen);
            prefix[dlen] = '\0';
            snprintf(pattern, PATH_MAX, "%s", token + dlen);
        }
        else
        {
            snprintf(dir_path, PATH_MAX, ".");
            snprintf(pattern, PATH_MAX, "%s", token);
            prefix[0] = '\0';
        }
    }
    else
    {
        if (last_slash == 0)
        {
            dir_path[0] = token[0];
            dir_path[1] = '\0';
            prefix[0] = token[0];
            prefix[1] = '\0';
        }
        else if (last_slash > 0 && token[last_slash - 1] == ':')
        {
            int cpy = (last_slash + 1 < PATH_MAX) ? (last_slash + 1) : (PATH_MAX - 1);
            memcpy(dir_path, token, (usize)cpy);
            dir_path[cpy] = '\0';
            memcpy(prefix, token, (usize)cpy);
            prefix[cpy] = '\0';
        }
        else
        {
            int dcpy = (last_slash < PATH_MAX) ? last_slash : (PATH_MAX - 1);
            memcpy(dir_path, token, (usize)dcpy);
            dir_path[dcpy] = '\0';
            int pcpy = (last_slash + 1 < PATH_MAX) ? (last_slash + 1) : (PATH_MAX - 1);
            memcpy(prefix, token, (usize)pcpy);
            prefix[pcpy] = '\0';
        }
        snprintf(pattern, PATH_MAX, "%s", token + last_slash + 1);
    }
    DIR *d = opendir(dir_path);
    int matches = 0;
    if (d)
    {
        char **found = NULL;
        int found_cap = 0;
        struct dirent *de;
        while ((de = readdir(d)) != NULL)
        {
            if (is_entry_glob_match(pattern, de->d_name))
            {
                if (matches >= found_cap)
                {
                    int ncap = (found_cap > 0) ? (found_cap * 2) : 32;
                    char **nf = (char **)realloc(found, (usize)ncap * sizeof(*nf));
                    if (!nf)
                        break;
                    found = nf;
                    found_cap = ncap;
                }
                char *dup = strdup(de->d_name);
                if (!dup)
                    break;
                found[matches++] = dup;
            }
        }
        closedir(d);
        if (matches > 1)
            qsort(found, (usize)matches, sizeof(found[0]), cmp_glob_str);
        for (int i = 0; i < matches; i++)
        {
            if (i > 0)
                glob__append_str(out_buf, out_pos, max_out, " ");
            snprintf(full, PATH_MAX, "%s%s", prefix, found[i]);
            if (strchr(full, ' '))
            {
                glob__append_str(out_buf, out_pos, max_out, "\"");
                glob__append_str(out_buf, out_pos, max_out, full);
                glob__append_str(out_buf, out_pos, max_out, "\"");
            }
            else
            {
                glob__append_str(out_buf, out_pos, max_out, full);
            }
            free(found[i]);
        }
        free(found);
    }
    free(dir_path);
    free(pattern);
    free(prefix);
    free(full);
    if (matches == 0)
        glob__append_str(out_buf, out_pos, max_out, token);
}
void shell__expand_globs(const char *input, char *out_buf, int max_out)
{
    if (is_shell_noglob__)
    {
        snprintf(out_buf, (usize)max_out, "%s", input ? input : "");
        return;
    }
    int out_pos = 0;
    out_buf[0] = '\0';
    usize in_len = input ? strlen(input) : 0;
    usize tok_cap = in_len + 16;
    if (tok_cap > SHELL_LINE_MAX)
        tok_cap = SHELL_LINE_MAX;
    char *token = (char *)malloc(tok_cap);
    if (!token)
    {
        snprintf(out_buf, (usize)max_out, "%s", input ? input : "");
        return;
    }
    int i = 0;
    while (input[i] && out_pos < max_out - 1)
    {
        if (input[i] == ' ' || input[i] == '\t' || input[i] == '\n' || input[i] == SHELL_CTL_DELIM)
        {
            out_buf[out_pos++] = input[i++];
            out_buf[out_pos] = '\0';
            continue;
        }
        if (input[i] == '"' || input[i] == '\'')
        {
            char quote = input[i++];
            out_buf[out_pos++] = quote;
            while (input[i] && input[i] != quote && out_pos < max_out - 3)
            {
                if (input[i] == SHELL_CTL_ESC && input[i + 1])
                {
                    out_buf[out_pos++] = input[i++];
                    out_buf[out_pos++] = input[i++];
                    continue;
                }
                if (quote == '"' && input[i] == '\\' && input[i + 1])
                {
                    out_buf[out_pos++] = input[i++];
                    out_buf[out_pos++] = input[i++];
                    continue;
                }
                out_buf[out_pos++] = input[i++];
            }
            if (input[i] == quote && out_pos < max_out - 1)
                out_buf[out_pos++] = input[i++];
            out_buf[out_pos] = '\0';
            continue;
        }
        int t = 0;
        while (input[i] && input[i] != ' ' && input[i] != '\t' && input[i] != '\n' && input[i] != SHELL_CTL_DELIM && input[i] != '"' && input[i] != '\'' && t < (int)tok_cap - 2)
        {
            if (input[i] == SHELL_CTL_ESC && input[i + 1])
            {
                token[t++] = input[i++];
                token[t++] = input[i++];
                continue;
            }
            if (input[i] == '\\' && input[i + 1])
            {
                token[t++] = input[i++];
                token[t++] = input[i++];
                continue;
            }
            token[t++] = input[i++];
        }
        token[t] = '\0';
        glob__expand_token(token, out_buf, &out_pos, max_out);
    }
    free(token);
}

// end