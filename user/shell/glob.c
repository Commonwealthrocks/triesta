// glob.c
// last updated: 17/11/2026
#include "shell.h"
bool has_prefix_ci(const char *str, const char *prefix)
{
    while (*prefix)
    {
        char c1 = *str++;
        char c2 = *prefix++;
        if (c1 >= 'a' && c1 <= 'z')
            c1 -= 32;
        if (c2 >= 'a' && c2 <= 'z')
            c2 -= 32;
        if (c1 != c2)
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
    while (*pat)
    {
        if (*pat == '*')
        {
            while (*pat == '*')
                pat++;
            if (!*pat)
                return true;
            while (*str)
            {
                if (is_glob_match(pat, str))
                    return true;
                str++;
            }
            return false;
        }
        else if (*pat == '?')
        {
            if (!*str)
                return false;
            pat++;
            str++;
        }
        else
        {
            char c1 = *pat;
            char c2 = *str;
            if (c1 >= 'a' && c1 <= 'z')
                c1 -= 32;
            if (c2 >= 'a' && c2 <= 'z')
                c2 -= 32;
            if (c1 != c2)
                return false;
            pat++;
            str++;
        }
    }
    return *str == '\0';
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
        if (*p == '*' || *p == '?')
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
        if (token[i] == '/' || token[i] == '\\')
            last_slash = i;
    }
    char dir_path[256];
    char pattern[256];
    char prefix[256];
    if (last_slash == -1)
    {
        strcpy(dir_path, ".");
        strcpy(pattern, token);
        prefix[0] = '\0';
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
    struct tin_dirent entries[128];
    int count = triesta_readdir(dir_path, entries, 128);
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
    if (matches == 0)
        glob__append_str(out_buf, out_pos, max_out, token);
}
void shell__expand_globs(const char *input, char *out_buf, int max_out)
{
    int out_pos = 0;
    out_buf[0] = '\0';
    int i = 0;
    while (input[i] && out_pos < max_out - 1)
    {
        if (input[i] == ' ' || input[i] == '\t')
        {
            out_buf[out_pos++] = input[i++];
            out_buf[out_pos] = '\0';
            continue;
        }
        if (input[i] == '"' || input[i] == '\'')
        {
            char quote = input[i++];
            out_buf[out_pos++] = quote;
            while (input[i] && input[i] != quote && out_pos < max_out - 2)
                out_buf[out_pos++] = input[i++];
            if (input[i] == quote)
                out_buf[out_pos++] = input[i++];
            out_buf[out_pos] = '\0';
            continue;
        }
        char token[256];
        int t = 0;
        while (input[i] && input[i] != ' ' && input[i] != '\t' && input[i] != '"' && input[i] != '\'' && t < 255)
            token[t++] = input[i++];
        token[t] = '\0';
        glob__expand_token(token, out_buf, &out_pos, max_out);
    }
}

// end