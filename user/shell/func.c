// func.c
// last updated: 26/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
struct shell_func_ent
{
    char name_[256];
    char *body_;
};
static struct shell_func_ent *shell_funcs__ = NULL;
static int shell_func_cnt__ = 0;
static int shell_func_cap__ = 0;
bool has_shell_funcs(void)
{
    return shell_func_cnt__ > 0;
}
int shell__func_count(void)
{
    return shell_func_cnt__;
}
static bool is_func_ident_char(char c, bool is_first)
{
    return is_first ? (isalpha((u8)c) || c == '_') : (isalnum((u8)c) || c == '_');
}
bool ctrl__is_func_hdr_prefix(const char *s, int len)
{
    int i = 0;
    bool has_kw = false;
    while (i < len && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (i + 8 < len && strncmp(s + i, "function", 8) == 0 && (s[i + 8] == ' ' || s[i + 8] == '\t'))
    {
        has_kw = true;
        i += 8;
        while (i < len && (s[i] == ' ' || s[i] == '\t'))
            i++;
    }
    if (i >= len || !is_func_ident_char(s[i], true))
        return false;
    while (i < len && is_func_ident_char(s[i], false))
        i++;
    while (i < len && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (i < len && s[i] == '(')
    {
        i++;
        while (i < len && (s[i] == ' ' || s[i] == '\t'))
            i++;
        if (i >= len || s[i] != ')')
            return false;
        i++;
    }
    else if (!has_kw)
    {
        return false;
    }
    while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n'))
        i++;
    return i == len;
}
bool ctrl__parse_func_def(const char *s, char *out_name, usize name_cap, int *out_body_start, int *out_body_end)
{
    int i = 0;
    bool has_func_kw = false;
    while (s[i] == ' ' || s[i] == '\t')
        i++;
    if (strncmp(s + i, "function", 8) == 0 && (s[i + 8] == ' ' || s[i + 8] == '\t'))
    {
        has_func_kw = true;
        i += 8;
        while (s[i] == ' ' || s[i] == '\t')
            i++;
    }
    if (!is_func_ident_char(s[i], true))
        return false;
    int ns = i;
    while (is_func_ident_char(s[i], false))
        i++;
    int nlen = i - ns;
    if (nlen <= 0 || (usize)nlen >= name_cap)
        return false;
    while (s[i] == ' ' || s[i] == '\t')
        i++;
    if (s[i] == '(')
    {
        i++;
        while (s[i] == ' ' || s[i] == '\t')
            i++;
        if (s[i] != ')')
            return false;
        i++;
    }
    else if (!has_func_kw)
    {
        return false;
    }
    for (;;)
    {
        while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n')
            i++;
        if (s[i] == '#')
        {
            while (s[i] && s[i] != '\n')
                i++;
            continue;
        }
        break;
    }
    if (s[i] != '{')
        return false;
    int brace_open = i;
    i++;
    int depth = 1;
    while (s[i] && depth > 0)
    {
        char c = s[i];
        if (c == '\\' && s[i + 1])
        {
            i += 2;
            continue;
        }
        if (c == '\'')
        {
            i++;
            while (s[i] && s[i] != '\'')
                i++;
            if (s[i])
                i++;
            continue;
        }
        if (c == '"')
        {
            int e = shell__skip_double_quote(s, i);
            i = s[e] ? (e + 1) : e;
            continue;
        }
        if (c == '`')
        {
            i++;
            while (s[i] && s[i] != '`')
            {
                if (s[i] == '\\' && s[i + 1])
                    i += 2;
                else
                    i++;
            }
            if (s[i])
                i++;
            continue;
        }
        if (c == '$' && s[i + 1] == '(' && s[i + 2] == '(')
        {
            int e = shell__find_arith_end(s, i + 3);
            if (e >= 0)
            {
                i = e + 2;
                continue;
            }
        }
        if (c == '$' && s[i + 1] == '(')
        {
            int e = shell__find_cmdsub_end(s, i + 2);
            if (e >= 0)
            {
                i = e + 1;
                continue;
            }
        }
        if (c == '$' && s[i + 1] == '{')
        {
            int e = shell__find_brace_end(s, i + 2);
            if (e >= 0)
            {
                i = e + 1;
                continue;
            }
        }
        if (c == '#' && (i == brace_open + 1 || s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\n' || s[i - 1] == ';'))
        {
            while (s[i] && s[i] != '\n')
                i++;
            continue;
        }
        if (c == '{' && ctrl__is_kw_delim(s[i + 1]) && (i == brace_open + 1 || ctrl__is_kw_delim(s[i - 1])))
            depth++;
        else if (c == '}' && ctrl__is_kw_delim(s[i + 1]) && (i == brace_open + 1 || ctrl__is_kw_delim(s[i - 1])))
            depth--;
        i++;
    }
    if (depth != 0)
        return false;
    memcpy(out_name, s + ns, (usize)nlen);
    out_name[nlen] = '\0';
    *out_body_start = brace_open + 1;
    *out_body_end = i - 1;
    return true;
}
void ctrl__store_func(const char *name, const char *body, int len)
{
    for (int i = 0; i < shell_func_cnt__; i++)
    {
        if (strcmp(shell_funcs__[i].name_, name) == 0)
        {
            free(shell_funcs__[i].body_);
            shell_funcs__[i].body_ = ctrl__dup_slice(body, 0, len);
            return;
        }
    }
    if (shell_func_cnt__ >= shell_func_cap__)
    {
        int ncap = (shell_func_cap__ > 0) ? (shell_func_cap__ * 2) : 32;
        struct shell_func_ent *nf = (struct shell_func_ent *)realloc(shell_funcs__, (usize)ncap * sizeof(*nf));
        if (!nf)
            return;
        shell_funcs__ = nf;
        shell_func_cap__ = ncap;
    }
    snprintf(shell_funcs__[shell_func_cnt__].name_, sizeof(shell_funcs__[0].name_), "%s", name);
    shell_funcs__[shell_func_cnt__].body_ = ctrl__dup_slice(body, 0, len);
    shell_func_cnt__++;
}
bool shell__is_func_defined(const char *name)
{
    if (!name || !name[0])
        return false;
    for (int i = 0; i < shell_func_cnt__; i++)
    {
        if (strcmp(shell_funcs__[i].name_, name) == 0)
            return true;
    }
    return false;
}
bool shell__try_call_func(const char *cmd, int argc, char **argv, int *out_rc)
{
    if (!cmd || !cmd[0])
        return false;
    for (int i = 0; i < shell_func_cnt__; i++)
    {
        if (strcmp(shell_funcs__[i].name_, cmd) == 0)
        {
            struct shell_pos_frame pos_frame;
            shell__push_pos_args(&pos_frame, (argc > 1) ? (argc - 1) : 0, (argc > 1) ? &argv[1] : NULL);
            bool was_returning = shell_func_returning__;
            int saved_code = shell_func_retcode__;
            shell_func_returning__ = false;
            shell_func_retcode__ = 0;
            int rc = shell__exec_posix_block(shell_funcs__[i].body_ ? shell_funcs__[i].body_ : "");
            if (shell_func_returning__)
                rc = shell_func_retcode__;
            shell__pop_pos_args(&pos_frame);
            shell_func_returning__ = was_returning;
            shell_func_retcode__ = saved_code;
            *out_rc = rc;
            return true;
        }
    }
    return false;
}

// end