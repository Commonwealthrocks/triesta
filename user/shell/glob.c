// glob.c
// last updated: 12/12/2026
#include "shell.h"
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
    char dir_path[256];
    char pattern[256];
    char prefix[256];
    if (last_slash == -1)
    {
        usize dlen = 0;
        if (is_glob_drive_prefix(token, &dlen))
        {
            memcpy(dir_path, token, dlen);
            dir_path[dlen] = '/';
            dir_path[dlen + 1] = '\0';
            memcpy(prefix, token, dlen);
            prefix[dlen] = '\0';
            strcpy(pattern, token + dlen);
        }
        else
        {
            strcpy(dir_path, ".");
            strcpy(pattern, token);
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
            for (int i = 0; i <= last_slash; i++)
            {
                dir_path[i] = token[i];
                prefix[i] = token[i];
            }
            dir_path[last_slash + 1] = '\0';
            prefix[last_slash + 1] = '\0';
        }
        else
        {
            for (int i = 0; i < last_slash; i++)
                dir_path[i] = token[i];
            dir_path[last_slash] = '\0';
            for (int i = 0; i <= last_slash; i++)
                prefix[i] = token[i];
            prefix[last_slash + 1] = '\0';
        }
        strcpy(pattern, token + last_slash + 1);
    }
    struct tin_dirent *entries = (struct tin_dirent *)malloc(sizeof(struct tin_dirent) * 1024);
    int count = entries ? triesta_readdir(dir_path, entries, 1024) : -1;
    int matches = 0;
    if (count > 0)
    {
        for (int i = 0; i < count; i++)
        {
            if (is_entry_glob_match(pattern, entries[i].name))
            {
                if (matches > 0)
                    glob__append_str(out_buf, out_pos, max_out, " ");
                char full[256];
                snprintf(full, sizeof(full), "%s%s", prefix,
                         entries[i].name);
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
                matches++;
            }
        }
    }
    free(entries);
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