// expand.c
// last updated: 07/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
#include <sys/wait.h>
bool has_shell_cmdsub__ = false;
int shell_cmdsub_rc__ = 0;
static void expand__check_nounset(const char *name, const char *val)
{
    if (val != NULL || !is_shell_nounset__ || !name || !name[0])
        return;
    if (!has_shell_nounset_err__)
        fprintf(stderr, "sh: %s: unbound variable\n", name);
    has_shell_nounset_err__ = true;
    if (!is_shell_interactive__)
    {
        has_shell_exit__ = true;
        shell_exit_code__ = 1;
    }
}
static bool is_ident_start(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
static bool is_ident_char(char c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}
static void expand__append_int(char *out_buf, int *out_o, int max_out, int val)
{
    int avail = max_out - *out_o;
    if (avail <= 1)
        return;
    int w = snprintf(out_buf + *out_o, (usize)avail, "%d", val);
    if (w > 0)
        *out_o += (w < avail) ? w : (avail - 1);
}
static int cmdsub__find_end(const char *s, int start)
{
    int depth = 1;
    char q = 0;
    for (int i = start; s[i]; i++)
    {
        if (s[i] == '\\' && s[i + 1] && q != '\'')
        {
            i++;
            continue;
        }
        if (s[i] == '\'' || s[i] == '"')
        {
            if (q == 0)
                q = s[i];
            else if (q == s[i])
                q = 0;
            continue;
        }
        if (q == 0)
        {
            if (s[i] == '(')
                depth++;
            else if (s[i] == ')')
            {
                depth--;
                if (depth == 0)
                    return i;
            }
        }
    }
    return -1;
}
static void expand__append_str(char *out_buf, int *out_o, int max_out, const char *s)
{
    while (s && *s && *out_o < max_out - 1)
        out_buf[(*out_o)++] = *s++;
}
static void expand__append_i64(char *out_buf, int *out_o, int max_out, i64 val)
{
    int avail = max_out - *out_o;
    if (avail <= 1)
        return;
    int w = snprintf(out_buf + *out_o, (usize)avail, "%lld", (long long)val);
    if (w > 0)
        *out_o += (w < avail) ? w : (avail - 1);
}
static const char *expand__lookup_var(const char *varname, char num_buf[32])
{
    if (strcmp(varname, "LINENO") == 0)
    {
        snprintf(num_buf, 32, "%d", shell_lineno__);
        return num_buf;
    }
    return getenv(varname);
}
static const char *expand__lookup_param(const char *name)
{
    if (!name || !name[0])
        return NULL;
    if (strcmp(name, "LINENO") == 0)
    {
        static char lineno_buf[32];
        snprintf(lineno_buf, sizeof(lineno_buf), "%d", shell_lineno__);
        return lineno_buf;
    }
    if (name[0] == '0' && name[1] == '\0')
        return shell_arg0__;
    bool is_all_digits = true;
    for (int i = 0; name[i]; i++)
    {
        if (name[i] < '0' || name[i] > '9')
        {
            is_all_digits = false;
            break;
        }
    }
    if (is_all_digits)
    {
        int idx = atoi(name) - 1;
        return (idx >= 0 && idx < shell_pos_argc__ && shell_pos_argv__) ? shell_pos_argv__[idx] : NULL;
    }
    return getenv(name);
}
static int expand__find_brace_end(const char *s, int start)
{
    int depth = 1;
    char q = 0;
    for (int i = start; s[i]; i++)
    {
        if (s[i] == '\\' && s[i + 1] && q != '\'')
        {
            i++;
            continue;
        }
        if (s[i] == '\'' || s[i] == '"')
        {
            if (q == 0)
                q = s[i];
            else if (q == s[i])
                q = 0;
            continue;
        }
        if (q == 0)
        {
            if (s[i] == '{')
                depth++;
            else if (s[i] == '}')
            {
                depth--;
                if (depth == 0)
                    return i;
            }
        }
    }
    return -1;
}
static int expand__find_arith_end(const char *s, int start)
{
    int depth = 2;
    for (int i = start; s[i]; i++)
    {
        if (s[i] == '(')
            depth++;
        else if (s[i] == ')')
        {
            depth--;
            if (depth == 1 && s[i + 1] == ')')
                return i;
        }
    }
    return -1;
}
static void expand__append_val_n(char *out_buf, int *out_o, int max_out, const char *s, int slen, bool is_in_double)
{
    if (!s || slen <= 0)
        return;
    bool is_posix = (shell_posix_mode__ || shell_path_div__ == CMD_DIV_SLASH);
    const char *raw_ifs = getenv("IFS");
    const char *eff_ifs = raw_ifs ? raw_ifs : " \t\n";
    for (int k = 0; k < slen && *out_o < max_out - 1; k++)
    {
        char c = s[k];
        if (c == SHELL_CTL_ESC || c == SHELL_CTL_DELIM)
        {
            if (*out_o < max_out - 2)
            {
                out_buf[(*out_o)++] = SHELL_CTL_ESC;
                out_buf[(*out_o)++] = c;
            }
            continue;
        }
        if (is_in_double)
        {
            if ((c == '"' || c == '\\' || c == '\'' || c == '$' || c == '`' ||
                 (!shell_posix_mode__ && c == '%')) &&
                *out_o < max_out - 2)
                out_buf[(*out_o)++] = SHELL_CTL_ESC;
            if (*out_o < max_out - 1)
                out_buf[(*out_o)++] = c;
            continue;
        }
        if (eff_ifs[0] && strchr(eff_ifs, c) != NULL)
        {
            if (c == ' ' || c == '\t' || c == '\n')
                out_buf[(*out_o)++] = c;
            else
                out_buf[(*out_o)++] = SHELL_CTL_DELIM;
            continue;
        }
        bool should_esc = (c == '\\' || c == '"' || c == '\'' || c == '$' || c == '`' ||
                           (!shell_posix_mode__ && c == '%'));
        if (!should_esc && (is_posix || raw_ifs) && (c == ' ' || c == '\t' || c == '\n'))
            should_esc = true;
        if (should_esc && *out_o < max_out - 2)
            out_buf[(*out_o)++] = SHELL_CTL_ESC;
        if (*out_o < max_out - 1)
            out_buf[(*out_o)++] = c;
    }
}
static void expand__append_val(char *out_buf, int *out_o, int max_out, const char *s, bool is_in_double)
{
    if (!s)
        return;
    expand__append_val_n(out_buf, out_o, max_out, s, (int)strlen(s), is_in_double);
}
static void expand__append_quoted_argv(char *out_buf, int *out_o, int max_out)
{
    for (int p = 0; p < shell_pos_argc__; p++)
    {
        if (p > 0 && *out_o < max_out - 1)
            out_buf[(*out_o)++] = ' ';
        if (*out_o < max_out - 1)
            out_buf[(*out_o)++] = '"';
        const char *s = shell_pos_argv__[p] ? shell_pos_argv__[p] : "";
        expand__append_val(out_buf, out_o, max_out, s, true);
        if (*out_o < max_out - 1)
            out_buf[(*out_o)++] = '"';
    }
}
static void expand__append_in_double_argv(char *out_buf, int *out_o, int max_out)
{
    for (int p = 0; p < shell_pos_argc__; p++)
    {
        if (p > 0 && *out_o < max_out - 3)
        {
            out_buf[(*out_o)++] = '"';
            out_buf[(*out_o)++] = ' ';
            out_buf[(*out_o)++] = '"';
        }
        expand__append_val(out_buf, out_o, max_out, shell_pos_argv__[p], true);
    }
}
static void expand__append_joined_argv(char *out_buf, int *out_o, int max_out)
{
    for (int p = 0; p < shell_pos_argc__; p++)
    {
        if (p > 0 && *out_o < max_out - 1)
            out_buf[(*out_o)++] = ' ';
        expand__append_str(out_buf, out_o, max_out, shell_pos_argv__[p]);
    }
}
static void expand__brace_expr(const char *expr, char *out_buf, int *out_o, int max_out, bool is_quote_argv)
{
    if (expr[0] == '#' && expr[1] != '\0')
    {
        if ((expr[1] == '@' || expr[1] == '*') && expr[2] == '\0')
        {
            expand__append_int(out_buf, out_o, max_out, shell_pos_argc__);
            return;
        }
        const char *v = expand__lookup_param(expr + 1);
        expand__check_nounset(expr + 1, v);
        expand__append_int(out_buf, out_o, max_out, v ? (int)strlen(v) : 0);
        return;
    }
    int k = 0;
    if (expr[0] == '?' || expr[0] == '$' || expr[0] == '#' || expr[0] == '@' || expr[0] == '*' || expr[0] == '-')
        k = 1;
    else if (expr[0] >= '0' && expr[0] <= '9')
    {
        while (expr[k] >= '0' && expr[k] <= '9')
            k++;
    }
    else
    {
        while (is_ident_char(expr[k]))
            k++;
    }
    char varname[SHELL_VARNAME_MAX];
    int vlen = (k < SHELL_VARNAME_MAX - 1) ? k : (SHELL_VARNAME_MAX - 1);
    memcpy(varname, expr, (usize)vlen);
    varname[vlen] = '\0';
    const char *val = NULL;
    char num_tmp[32];
    bool is_special = false;
    if (strcmp(varname, "?") == 0)
    {
        snprintf(num_tmp, sizeof(num_tmp), "%d", shell_last_exit__);
        val = num_tmp;
        is_special = true;
    }
    else if (strcmp(varname, "$") == 0)
    {
        snprintf(num_tmp, sizeof(num_tmp), "%d", shell_root_pid__ ? shell_root_pid__ : (int)getpid());
        val = num_tmp;
        is_special = true;
    }
    else if (strcmp(varname, "#") == 0)
    {
        snprintf(num_tmp, sizeof(num_tmp), "%d", shell_pos_argc__);
        val = num_tmp;
        is_special = true;
    }
    else if (strcmp(varname, "-") == 0)
    {
        shell__fmt_opt_flags(num_tmp, sizeof(num_tmp));
        val = num_tmp;
        is_special = true;
    }
    else if (strcmp(varname, "@") == 0 || strcmp(varname, "*") == 0)
    {
        is_special = true;
        val = expand__lookup_param(varname);
    }
    else
    {
        val = expand__lookup_param(varname);
    }
    const char *op = expr + k;
    if (*op == '\0')
    {
        if (!is_special)
            expand__check_nounset(varname, val);
        expand__append_str(out_buf, out_o, max_out, val);
        return;
    }
    bool should_check_empty = (*op == ':');
    if (should_check_empty)
        op++;
    bool is_unset = (val == NULL) || (should_check_empty && val[0] == '\0');
    if (*op == '-' || *op == '=' || *op == '+' || *op == '?')
    {
        if (*op == '+' && !is_unset && strcmp(op + 1, "\"$@\"") == 0)
        {
            if (is_quote_argv)
                expand__append_quoted_argv(out_buf, out_o, max_out);
            else
                expand__append_joined_argv(out_buf, out_o, max_out);
            return;
        }
        char *word_exp = (char *)malloc(SHELL_LINE_MAX);
        if (!word_exp)
            return;
        shell__expand_word(op + 1, word_exp, SHELL_LINE_MAX);
        if (*op == '-')
            expand__append_str(out_buf, out_o, max_out, is_unset ? word_exp : val);
        else if (*op == '=')
        {
            if (is_unset && varname[0])
            {
                setenv(varname, word_exp, 1);
                expand__append_str(out_buf, out_o, max_out, word_exp);
            }
            else
                expand__append_str(out_buf, out_o, max_out, val);
        }
        else if (*op == '?')
        {
            if (is_unset)
            {
                fprintf(stderr, "sh: %s: %s\n", varname, word_exp[0] ? word_exp : "parameter null or not set");
                if (shell_posix_mode__)
                {
                    has_shell_exit__ = true;
                    shell_exit_code__ = 1;
                }
            }
            else
                expand__append_str(out_buf, out_o, max_out, val);
        }
        else
        {
            if (!is_unset)
                expand__append_str(out_buf, out_o, max_out, word_exp);
        }
        free(word_exp);
        return;
    }
    if (!should_check_empty && (*op == '%' || *op == '#'))
    {
        if (!val)
        {
            if (!is_special)
                expand__check_nounset(varname, val);
            return;
        }
        bool is_suffix = (*op == '%');
        bool is_longest = (op[1] == *op);
        const char *pat_raw = op + (is_longest ? 2 : 1);
        char pat[1024];
        shell__expand_word(pat_raw, pat, (int)sizeof(pat));
        int len = (int)strlen(val);
        if (is_suffix)
        {
            int cut = len;
            if (is_longest)
            {
                for (int p = 0; p <= len; p++)
                {
                    if (is_glob_match(pat, val + p))
                    {
                        cut = p;
                        break;
                    }
                }
            }
            else
            {
                for (int p = len; p >= 0; p--)
                {
                    if (is_glob_match(pat, val + p))
                    {
                        cut = p;
                        break;
                    }
                }
            }
            for (int c = 0; c < cut && *out_o < max_out - 1; c++)
                out_buf[(*out_o)++] = val[c];
        }
        else
        {
            int start_keep = 0;
            char *tmp = (char *)malloc(SHELL_LINE_MAX);
            if (tmp)
            {
                if (is_longest)
                {
                    for (int p = len; p >= 0; p--)
                    {
                        int cl = (p < SHELL_LINE_MAX - 1) ? p : (SHELL_LINE_MAX - 1);
                        memcpy(tmp, val, (usize)cl);
                        tmp[cl] = '\0';
                        if (is_glob_match(pat, tmp))
                        {
                            start_keep = p;
                            break;
                        }
                    }
                }
                else
                {
                    for (int p = 0; p <= len; p++)
                    {
                        int cl = (p < SHELL_LINE_MAX - 1) ? p : (SHELL_LINE_MAX - 1);
                        memcpy(tmp, val, (usize)cl);
                        tmp[cl] = '\0';
                        if (is_glob_match(pat, tmp))
                        {
                            start_keep = p;
                            break;
                        }
                    }
                }
                free(tmp);
            }
            expand__append_str(out_buf, out_o, max_out, val + start_keep);
        }
        return;
    }
    expand__append_str(out_buf, out_o, max_out, val);
}
static void cmdsub__run(const char *subcmd, char *out_buf, int *out_o, int max_out)
{
    int pfd[2];
    if (pipe(pfd) != 0)
        return;
    fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
    fflush(stdout);
    fflush(stderr);
    int pid = fork();
    if (pid < 0)
    {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }
    if (pid == 0)
    {
        is_shell_interactive__ = false;
        close(pfd[0]);
        dup2(pfd[1], 1);
        close(pfd[1]);
        int rc = shell__exec_posix_block(subcmd);
        fflush(stdout);
        _exit(has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc));
    }
    close(pfd[1]);
    int start_o = *out_o;
    while (*out_o < max_out - 1)
    {
        int avail = (max_out - 1) - *out_o;
        int n = read(pfd[0], (u8 *)(out_buf + *out_o), (u32)avail);
        if (n <= 0)
            break;
        *out_o += n;
    }
    if (*out_o >= max_out - 1)
    {
        char drain[256];
        while (read(pfd[0], (u8 *)drain, sizeof(drain)) > 0)
            ;
    }
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFEXITED(st))
        shell_cmdsub_rc__ = WEXITSTATUS(st);
    else if (WIFSIGNALED(st))
        shell_cmdsub_rc__ = 128 + WTERMSIG(st);
    else
        shell_cmdsub_rc__ = 1;
    has_shell_cmdsub__ = true;
    while (*out_o > start_o && (out_buf[*out_o - 1] == '\n' || out_buf[*out_o - 1] == '\r'))
        (*out_o)--;
}
static void cmdsub__run_escaped(const char *subcmd, char *out_buf, int *out_o, int max_out, bool is_in_double)
{
    char *raw = (char *)malloc((usize)max_out);
    if (!raw)
    {
        cmdsub__run(subcmd, out_buf, out_o, max_out);
        return;
    }
    int raw_len = 0;
    cmdsub__run(subcmd, raw, &raw_len, max_out);
    raw[raw_len] = '\0';
    expand__append_val_n(out_buf, out_o, max_out, raw, raw_len, is_in_double);
    free(raw);
}
void shell__expand_cmdsub(const char *in, char *out_buf, int max_out)
{
    if (!out_buf || max_out <= 0)
        return;
    if (!in)
    {
        out_buf[0] = '\0';
        return;
    }
    int i = 0;
    int o = 0;
    bool is_in_single = false;
    bool is_in_double = false;
    while (in[i] && o < max_out - 1)
    {
        if (in[i] == SHELL_CTL_ESC && in[i + 1])
        {
            if (o < max_out - 2)
            {
                out_buf[o++] = in[i++];
                out_buf[o++] = in[i++];
            }
            else
                break;
            continue;
        }
        if (in[i] == SHELL_CTL_DELIM)
        {
            out_buf[o++] = in[i++];
            continue;
        }
        if (!is_in_single && !is_in_double && in[i] == '\\' && in[i + 1] && is_shell_escape_char(in[i + 1]))
        {
            out_buf[o++] = in[i++];
            if (o < max_out - 1)
                out_buf[o++] = in[i++];
            continue;
        }
        if (is_in_double && in[i] == '\\' &&
            (in[i + 1] == '"' || in[i + 1] == '\\' || in[i + 1] == '$' || in[i + 1] == '`'))
        {
            out_buf[o++] = in[i++];
            if (o < max_out - 1)
                out_buf[o++] = in[i++];
            continue;
        }
        if (!is_in_double && in[i] == '\'')
        {
            is_in_single = !is_in_single;
            out_buf[o++] = in[i++];
            continue;
        }
        if (!is_in_single && in[i] == '"')
        {
            is_in_double = !is_in_double;
            out_buf[o++] = in[i++];
            continue;
        }
        if (is_in_single)
        {
            out_buf[o++] = in[i++];
            continue;
        }
        if (in[i] == '$' && in[i + 1] == '(' && in[i + 2] == '(')
        {
            int aend = expand__find_arith_end(in, i + 3);
            if (aend >= 0)
            {
                int copy_end = aend + 2;
                while (i < copy_end && o < max_out - 1)
                    out_buf[o++] = in[i++];
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '(')
        {
            int end = cmdsub__find_end(in, i + 2);
            if (end >= 0)
            {
                int slen = end - (i + 2);
                char *subcmd = (char *)malloc((usize)slen + 1);
                if (subcmd)
                {
                    memcpy(subcmd, in + i + 2, (usize)slen);
                    subcmd[slen] = '\0';
                    cmdsub__run_escaped(subcmd, out_buf, &o, max_out, is_in_double);
                    free(subcmd);
                }
                i = end + 1;
                continue;
            }
        }
        if (in[i] == '`')
        {
            int end = i + 1;
            while (in[end] && in[end] != '`')
            {
                if (in[end] == '\\' && in[end + 1])
                    end += 2;
                else
                    end++;
            }
            if (in[end] == '`')
            {
                int slen = end - (i + 1);
                char *subcmd = (char *)malloc((usize)slen + 1);
                if (subcmd)
                {
                    int p = 0;
                    for (int k = i + 1; k < end; k++)
                    {
                        if (in[k] == '\\' && (in[k + 1] == '`' || in[k + 1] == '\\' || in[k + 1] == '$' ||
                                              (is_in_double && in[k + 1] == '"')))
                            k++;
                        subcmd[p++] = in[k];
                    }
                    subcmd[p] = '\0';
                    cmdsub__run_escaped(subcmd, out_buf, &o, max_out, is_in_double);
                    free(subcmd);
                }
                i = end + 1;
                continue;
            }
        }
        out_buf[o++] = in[i++];
    }
    out_buf[o] = '\0';
}
void shell__expand_vars(const char *in, char *out_buf, int max_out)
{
    if (!out_buf || max_out <= 0)
        return;
    if (!in)
    {
        out_buf[0] = '\0';
        return;
    }
    int i = 0;
    int o = 0;
    bool is_in_single = false;
    bool is_in_double = false;
    while (in[i] && o < max_out - 1)
    {
        if (in[i] == SHELL_CTL_ESC && in[i + 1])
        {
            if (o < max_out - 2)
            {
                out_buf[o++] = in[i++];
                out_buf[o++] = in[i++];
            }
            else
                break;
            continue;
        }
        if (in[i] == SHELL_CTL_DELIM)
        {
            out_buf[o++] = in[i++];
            continue;
        }
        if (!is_in_single && !is_in_double && in[i] == '\\' && in[i + 1] && is_shell_escape_char(in[i + 1]))
        {
            if (in[i + 1] == '$' || (!shell_posix_mode__ && in[i + 1] == '%'))
            {
                out_buf[o++] = in[i + 1];
                i += 2;
                continue;
            }
            out_buf[o++] = in[i++];
            if (o < max_out - 1)
                out_buf[o++] = in[i++];
            continue;
        }
        if (is_in_double && in[i] == '\\' &&
            (in[i + 1] == '"' || in[i + 1] == '\\' || in[i + 1] == '$' || in[i + 1] == '`' ||
             (!shell_posix_mode__ && in[i + 1] == '%')))
        {
            if (in[i + 1] == '$' || (!shell_posix_mode__ && in[i + 1] == '%'))
            {
                out_buf[o++] = in[i + 1];
                i += 2;
                continue;
            }
            out_buf[o++] = in[i++];
            if (o < max_out - 1)
                out_buf[o++] = in[i++];
            continue;
        }
        if (!is_in_double && in[i] == '\'')
        {
            is_in_single = !is_in_single;
            out_buf[o++] = in[i++];
            continue;
        }
        if (!is_in_single && !is_in_double && in[i] == '"' && in[i + 1] == '$' && in[i + 2] == '@' && in[i + 3] == '"')
        {
            expand__append_quoted_argv(out_buf, &o, max_out);
            i += 4;
            continue;
        }
        if (!is_in_single && in[i] == '"')
        {
            is_in_double = !is_in_double;
            out_buf[o++] = in[i++];
            continue;
        }
        if (is_in_single)
        {
            out_buf[o++] = in[i++];
            continue;
        }
        if (in[i] == '$' && in[i + 1] == '(' && in[i + 2] == '(')
        {
            int aend = expand__find_arith_end(in, i + 3);
            if (aend >= 0)
            {
                int alen = aend - (i + 3);
                char *raw = (char *)malloc((usize)alen + 1);
                char *exp_expr = (char *)malloc(SHELL_LINE_MAX);
                if (raw && exp_expr)
                {
                    memcpy(raw, in + i + 3, (usize)alen);
                    raw[alen] = '\0';
                    shell__expand_word(raw, exp_expr, SHELL_LINE_MAX);
                    expand__append_i64(out_buf, &o, max_out, shell__eval_arith(exp_expr));
                }
                free(raw);
                free(exp_expr);
                i = aend + 2;
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '?')
        {
            expand__append_int(out_buf, &o, max_out, shell_last_exit__);
            i += 2;
        }
        else if (!shell_posix_mode__ && in[i] == '%' && strncmp(&in[i], "%ERRORLEVEL%", 12) == 0)
        {
            expand__append_int(out_buf, &o, max_out, shell_last_exit__);
            i += 12;
        }
        else if (in[i] == '$' && in[i + 1] == '$')
        {
            expand__append_int(out_buf, &o, max_out, shell_root_pid__ ? shell_root_pid__ : (int)getpid());
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '#')
        {
            expand__append_int(out_buf, &o, max_out, shell_pos_argc__);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '-')
        {
            char fbuf[16];
            shell__fmt_opt_flags(fbuf, sizeof(fbuf));
            expand__append_str(out_buf, &o, max_out, fbuf);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '@' && is_in_double)
        {
            expand__append_in_double_argv(out_buf, &o, max_out);
            i += 2;
        }
        else if (in[i] == '$' && (in[i + 1] == '@' || in[i + 1] == '*'))
        {
            for (int p = 0; p < shell_pos_argc__; p++)
            {
                if (p > 0 && o < max_out - 1)
                    out_buf[o++] = ' ';
                expand__append_val(out_buf, &o, max_out, shell_pos_argv__[p], is_in_double);
            }
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] >= '0' && in[i + 1] <= '9')
        {
            char nm[2] = {in[i + 1], '\0'};
            const char *pv = expand__lookup_param(nm);
            expand__check_nounset(nm, pv);
            expand__append_val(out_buf, &o, max_out, pv, is_in_double);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '{')
        {
            int end = expand__find_brace_end(in, i + 2);
            if (end >= 0)
            {
                int elen = end - (i + 2);
                char *expr = (char *)malloc((usize)elen + 1);
                if (expr)
                {
                    memcpy(expr, in + i + 2, (usize)elen);
                    expr[elen] = '\0';
                    if (strstr(expr, "+\"$@\"") != NULL)
                    {
                        if (!is_in_double)
                            expand__brace_expr(expr, out_buf, &o, max_out, true);
                        else if (expand__lookup_param("1"))
                            expand__append_in_double_argv(out_buf, &o, max_out);
                    }
                    else
                    {
                        char *tmp = (char *)malloc(SHELL_LINE_MAX);
                        if (tmp)
                        {
                            int to = 0;
                            expand__brace_expr(expr, tmp, &to, SHELL_LINE_MAX, false);
                            tmp[to] = '\0';
                            expand__append_val(out_buf, &o, max_out, tmp, is_in_double);
                            free(tmp);
                        }
                    }
                    free(expr);
                }
                i = end + 1;
            }
            else
            {
                out_buf[o++] = in[i++];
            }
        }
        else if (in[i] == '$' && is_ident_start(in[i + 1]))
        {
            int start = i + 1;
            int end = start;
            while (is_ident_char(in[end]))
                end++;
            char varname[SHELL_VARNAME_MAX];
            int vlen = end - start;
            if (vlen >= SHELL_VARNAME_MAX)
                vlen = SHELL_VARNAME_MAX - 1;
            strncpy(varname, &in[start], (usize)vlen);
            varname[vlen] = '\0';
            char lnbuf[32];
            const char *val = expand__lookup_var(varname, lnbuf);
            expand__check_nounset(varname, val);
            expand__append_val(out_buf, &o, max_out, val, is_in_double);
            i = end;
        }
        else if (!shell_posix_mode__ && in[i] == '%' && is_ident_start(in[i + 1]))
        {
            int start = i + 1;
            int end = start;
            while (is_ident_char(in[end]))
                end++;
            if (in[end] == '%')
            {
                char varname[SHELL_VARNAME_MAX];
                int vlen = end - start;
                if (vlen >= SHELL_VARNAME_MAX)
                    vlen = SHELL_VARNAME_MAX - 1;
                strncpy(varname, &in[start], (usize)vlen);
                varname[vlen] = '\0';
                char lnbuf[32];
                expand__append_str(out_buf, &o, max_out, expand__lookup_var(varname, lnbuf));
                i = end + 1;
            }
            else
            {
                out_buf[o++] = in[i++];
            }
        }
        else
        {
            out_buf[o++] = in[i++];
        }
    }
    out_buf[o] = '\0';
}
void shell__expand_heredoc(const char *in, char *out_buf, int max_out)
{
    if (!out_buf || max_out <= 0)
        return;
    if (!in)
    {
        out_buf[0] = '\0';
        return;
    }
    int i = 0;
    int o = 0;
    while (in[i] && o < max_out - 1)
    {
        if (in[i] == '\\' && (in[i + 1] == '$' || in[i + 1] == '`' || in[i + 1] == '\\'))
        {
            out_buf[o++] = in[i + 1];
            i += 2;
            continue;
        }
        if (in[i] == '$' && in[i + 1] == '(' && in[i + 2] == '(')
        {
            int aend = expand__find_arith_end(in, i + 3);
            if (aend >= 0)
            {
                int alen = aend - (i + 3);
                char *raw = (char *)malloc((usize)alen + 1);
                char *exp_expr = (char *)malloc(SHELL_LINE_MAX);
                if (raw && exp_expr)
                {
                    memcpy(raw, in + i + 3, (usize)alen);
                    raw[alen] = '\0';
                    shell__expand_heredoc(raw, exp_expr, SHELL_LINE_MAX);
                    expand__append_i64(out_buf, &o, max_out, shell__eval_arith(exp_expr));
                }
                free(raw);
                free(exp_expr);
                i = aend + 2;
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '(')
        {
            int end = cmdsub__find_end(in, i + 2);
            if (end >= 0)
            {
                int slen = end - (i + 2);
                char *subcmd = (char *)malloc((usize)slen + 1);
                if (subcmd)
                {
                    memcpy(subcmd, in + i + 2, (usize)slen);
                    subcmd[slen] = '\0';
                    cmdsub__run(subcmd, out_buf, &o, max_out);
                    free(subcmd);
                }
                i = end + 1;
                continue;
            }
        }
        if (in[i] == '`')
        {
            int end = i + 1;
            while (in[end] && in[end] != '`')
            {
                if (in[end] == '\\' && in[end + 1])
                    end += 2;
                else
                    end++;
            }
            if (in[end] == '`')
            {
                int slen = end - (i + 1);
                char *subcmd = (char *)malloc((usize)slen + 1);
                if (subcmd)
                {
                    int p = 0;
                    for (int k = i + 1; k < end; k++)
                    {
                        if (in[k] == '\\' && (in[k + 1] == '`' || in[k + 1] == '\\' || in[k + 1] == '$'))
                            k++;
                        subcmd[p++] = in[k];
                    }
                    subcmd[p] = '\0';
                    cmdsub__run(subcmd, out_buf, &o, max_out);
                    free(subcmd);
                }
                i = end + 1;
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '?')
        {
            expand__append_int(out_buf, &o, max_out, shell_last_exit__);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '$')
        {
            expand__append_int(out_buf, &o, max_out, shell_root_pid__ ? shell_root_pid__ : (int)getpid());
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '#')
        {
            expand__append_int(out_buf, &o, max_out, shell_pos_argc__);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '-')
        {
            char fbuf[16];
            shell__fmt_opt_flags(fbuf, sizeof(fbuf));
            expand__append_str(out_buf, &o, max_out, fbuf);
            i += 2;
        }
        else if (in[i] == '$' && (in[i + 1] == '@' || in[i + 1] == '*'))
        {
            for (int p = 0; p < shell_pos_argc__; p++)
            {
                if (p > 0 && o < max_out - 1)
                    out_buf[o++] = ' ';
                expand__append_str(out_buf, &o, max_out, shell_pos_argv__[p]);
            }
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] >= '0' && in[i + 1] <= '9')
        {
            char nm[2] = {in[i + 1], '\0'};
            const char *pv = expand__lookup_param(nm);
            expand__check_nounset(nm, pv);
            expand__append_str(out_buf, &o, max_out, pv);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '{')
        {
            int end = expand__find_brace_end(in, i + 2);
            if (end >= 0)
            {
                int elen = end - (i + 2);
                char *expr = (char *)malloc((usize)elen + 1);
                if (expr)
                {
                    memcpy(expr, in + i + 2, (usize)elen);
                    expr[elen] = '\0';
                    expand__brace_expr(expr, out_buf, &o, max_out, false);
                    free(expr);
                }
                i = end + 1;
            }
            else
            {
                out_buf[o++] = in[i++];
            }
        }
        else if (in[i] == '$' && is_ident_start(in[i + 1]))
        {
            int start = i + 1;
            int end = start;
            while (is_ident_char(in[end]))
                end++;
            char varname[SHELL_VARNAME_MAX];
            int vlen = end - start;
            if (vlen >= SHELL_VARNAME_MAX)
                vlen = SHELL_VARNAME_MAX - 1;
            strncpy(varname, &in[start], (usize)vlen);
            varname[vlen] = '\0';
            char lnbuf[32];
            const char *val = expand__lookup_var(varname, lnbuf);
            expand__check_nounset(varname, val);
            expand__append_str(out_buf, &o, max_out, val);
            i = end;
        }
        else
        {
            out_buf[o++] = in[i++];
        }
    }
    out_buf[o] = '\0';
}
void shell__expand_word(const char *in, char *out_buf, int max_out)
{
    if (!out_buf || max_out <= 0)
        return;
    if (!in)
    {
        out_buf[0] = '\0';
        return;
    }
    int i = 0;
    int o = 0;
    char q = 0;
    while (in[i] && o < max_out - 1)
    {
        if (q == '\'')
        {
            if (in[i] == '\'')
            {
                q = 0;
                i++;
                continue;
            }
            out_buf[o++] = in[i++];
            continue;
        }
        if (q == '"')
        {
            if (in[i] == '"')
            {
                q = 0;
                i++;
                continue;
            }
            if (in[i] == '\\' && (in[i + 1] == '"' || in[i + 1] == '\\' || in[i + 1] == '$' || in[i + 1] == '`'))
            {
                out_buf[o++] = in[i + 1];
                i += 2;
                continue;
            }
        }
        else
        {
            if (in[i] == '\'' || in[i] == '"')
            {
                q = in[i++];
                continue;
            }
            if (in[i] == '\\' && is_shell_escape_char(in[i + 1]))
            {
                out_buf[o++] = in[i + 1];
                i += 2;
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '(' && in[i + 2] == '(')
        {
            int aend = expand__find_arith_end(in, i + 3);
            if (aend >= 0)
            {
                int alen = aend - (i + 3);
                char *raw = (char *)malloc((usize)alen + 1);
                char *exp_expr = (char *)malloc(SHELL_LINE_MAX);
                if (raw && exp_expr)
                {
                    memcpy(raw, in + i + 3, (usize)alen);
                    raw[alen] = '\0';
                    shell__expand_word(raw, exp_expr, SHELL_LINE_MAX);
                    expand__append_i64(out_buf, &o, max_out, shell__eval_arith(exp_expr));
                }
                free(raw);
                free(exp_expr);
                i = aend + 2;
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '(')
        {
            int end = cmdsub__find_end(in, i + 2);
            if (end >= 0)
            {
                int slen = end - (i + 2);
                char *subcmd = (char *)malloc((usize)slen + 1);
                if (subcmd)
                {
                    memcpy(subcmd, in + i + 2, (usize)slen);
                    subcmd[slen] = '\0';
                    cmdsub__run(subcmd, out_buf, &o, max_out);
                    free(subcmd);
                }
                i = end + 1;
                continue;
            }
        }
        if (in[i] == '`')
        {
            int end = i + 1;
            while (in[end] && in[end] != '`')
            {
                if (in[end] == '\\' && in[end + 1])
                    end += 2;
                else
                    end++;
            }
            if (in[end] == '`')
            {
                int slen = end - (i + 1);
                char *subcmd = (char *)malloc((usize)slen + 1);
                if (subcmd)
                {
                    int p = 0;
                    for (int k = i + 1; k < end; k++)
                    {
                        if (in[k] == '\\' && (in[k + 1] == '`' || in[k + 1] == '\\' || in[k + 1] == '$'))
                            k++;
                        subcmd[p++] = in[k];
                    }
                    subcmd[p] = '\0';
                    cmdsub__run(subcmd, out_buf, &o, max_out);
                    free(subcmd);
                }
                i = end + 1;
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '?')
        {
            expand__append_int(out_buf, &o, max_out, shell_last_exit__);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '$')
        {
            expand__append_int(out_buf, &o, max_out, shell_root_pid__ ? shell_root_pid__ : (int)getpid());
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '#')
        {
            expand__append_int(out_buf, &o, max_out, shell_pos_argc__);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '-')
        {
            char fbuf[16];
            shell__fmt_opt_flags(fbuf, sizeof(fbuf));
            expand__append_str(out_buf, &o, max_out, fbuf);
            i += 2;
        }
        else if (in[i] == '$' && (in[i + 1] == '@' || in[i + 1] == '*'))
        {
            for (int p = 0; p < shell_pos_argc__; p++)
            {
                if (p > 0 && o < max_out - 1)
                    out_buf[o++] = ' ';
                expand__append_str(out_buf, &o, max_out, shell_pos_argv__[p]);
            }
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] >= '0' && in[i + 1] <= '9')
        {
            char nm[2] = {in[i + 1], '\0'};
            const char *pv = expand__lookup_param(nm);
            expand__check_nounset(nm, pv);
            expand__append_str(out_buf, &o, max_out, pv);
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '{')
        {
            int end = expand__find_brace_end(in, i + 2);
            if (end >= 0)
            {
                int elen = end - (i + 2);
                char *expr = (char *)malloc((usize)elen + 1);
                if (expr)
                {
                    memcpy(expr, in + i + 2, (usize)elen);
                    expr[elen] = '\0';
                    expand__brace_expr(expr, out_buf, &o, max_out, false);
                    free(expr);
                }
                i = end + 1;
            }
            else
            {
                out_buf[o++] = in[i++];
            }
        }
        else if (in[i] == '$' && is_ident_start(in[i + 1]))
        {
            int start = i + 1;
            int end = start;
            while (is_ident_char(in[end]))
                end++;
            char varname[SHELL_VARNAME_MAX];
            int vlen = end - start;
            if (vlen >= SHELL_VARNAME_MAX)
                vlen = SHELL_VARNAME_MAX - 1;
            strncpy(varname, &in[start], (usize)vlen);
            varname[vlen] = '\0';
            char lnbuf[32];
            const char *val = expand__lookup_var(varname, lnbuf);
            expand__check_nounset(varname, val);
            expand__append_str(out_buf, &o, max_out, val);
            i = end;
        }
        else
        {
            out_buf[o++] = in[i++];
        }
    }
    out_buf[o] = '\0';
}

// end