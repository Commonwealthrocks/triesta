// expand.c
// last updated: 27/12/2026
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
static int skip_backtick(const char *s, int bt_pos)
{
    int i = bt_pos + 1;
    while (s[i])
    {
        if (s[i] == '\\' && s[i + 1])
        {
            i += 2;
            continue;
        }
        if (s[i] == '`')
            return i;
        i++;
    }
    return i;
}
int shell__skip_double_quote(const char *s, int q_pos)
{
    int i = q_pos + 1;
    while (s[i])
    {
        if (s[i] == '\\' &&
            (s[i + 1] == '"' || s[i + 1] == '\\' || s[i + 1] == '$' || s[i + 1] == '`'))
        {
            i += 2;
            continue;
        }
        if (s[i] == '"')
            return i;
        if (s[i] == '`')
        {
            i = skip_backtick(s, i);
            if (!s[i])
                return i;
            i++;
            continue;
        }
        if (s[i] == '$' && s[i + 1] == '(' && s[i + 2] == '(')
        {
            int e = shell__find_arith_end(s, i + 3);
            if (e >= 0)
            {
                i = e + 2;
                continue;
            }
        }
        if (s[i] == '$' && s[i + 1] == '(')
        {
            int e = shell__find_cmdsub_end(s, i + 2);
            if (e >= 0)
            {
                i = e + 1;
                continue;
            }
        }
        if (s[i] == '$' && s[i + 1] == '{')
        {
            int e = shell__find_brace_end(s, i + 2);
            if (e >= 0)
            {
                i = e + 1;
                continue;
            }
        }
        i++;
    }
    return i;
}
int shell__find_cmdsub_end(const char *s, int start)
{
    u8 blk[512];
    int top = 0;
    blk[top++] = 4;
    bool is_at_cmd = true;
    for (int i = start; s[i]; i++)
    {
        char c = s[i];
        if (c == '\\' && s[i + 1])
        {
            i++;
            is_at_cmd = false;
            continue;
        }
        if (c == '\'')
        {
            i++;
            while (s[i] && s[i] != '\'')
                i++;
            if (!s[i])
                return -1;
            is_at_cmd = false;
            continue;
        }
        if (c == '"')
        {
            i = shell__skip_double_quote(s, i);
            if (!s[i])
                return -1;
            is_at_cmd = false;
            continue;
        }
        if (c == '`')
        {
            i = skip_backtick(s, i);
            if (!s[i])
                return -1;
            is_at_cmd = false;
            continue;
        }
        if (c == '$' && s[i + 1] == '(' && s[i + 2] == '(')
        {
            int e = shell__find_arith_end(s, i + 3);
            if (e >= 0)
            {
                i = e + 1;
                is_at_cmd = false;
                continue;
            }
        }
        if (c == '$' && s[i + 1] == '(')
        {
            int e = shell__find_cmdsub_end(s, i + 2);
            if (e >= 0)
            {
                i = e;
                is_at_cmd = false;
                continue;
            }
        }
        if (c == '$' && s[i + 1] == '{')
        {
            int e = shell__find_brace_end(s, i + 2);
            if (e >= 0)
            {
                i = e;
                is_at_cmd = false;
                continue;
            }
        }
        if (c == '#' &&
            (i == start || s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\n' || s[i - 1] == ';'))
        {
            while (s[i] && s[i] != '\n')
                i++;
            if (!s[i])
                return -1;
            is_at_cmd = true;
            continue;
        }
        u8 tb = (top > 0) ? blk[top - 1] : 0;
        if (tb == 2)
        {
            if (c == ')')
            {
                blk[top - 1] = 3;
                is_at_cmd = true;
                continue;
            }
            if (c == '(' || c == '|' || c == ' ' || c == '\t' || c == '\n' || c == '\r')
            {
                if (c == '\n' || c == '(')
                    is_at_cmd = true;
                continue;
            }
            if (is_at_cmd && ctrl__is_kw_at(s, i, "esac"))
            {
                top--;
                i += 3;
                is_at_cmd = false;
                continue;
            }
            is_at_cmd = false;
            continue;
        }
        if (c == '(')
        {
            if (top < 512)
                blk[top++] = 4;
            is_at_cmd = true;
            continue;
        }
        if (c == ')')
        {
            if (top == 1 && tb == 4)
                return i;
            if (tb == 4)
                top--;
            is_at_cmd = true;
            continue;
        }
        if (c == ';' && s[i + 1] == ';' && tb == 3)
        {
            blk[top - 1] = 2;
            i++;
            is_at_cmd = true;
            continue;
        }
        if (c == ';' || c == '\n' || c == '|' || c == '&' || c == '{')
        {
            is_at_cmd = true;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r')
            continue;
        if (tb == 1 && ctrl__is_kw_at(s, i, "in"))
        {
            blk[top - 1] = 2;
            i += 1;
            is_at_cmd = true;
            continue;
        }
        if (is_at_cmd)
        {
            if (ctrl__is_kw_at(s, i, "case") && s[i + 4] != ')')
            {
                if (top < 512)
                    blk[top++] = 1;
                i += 3;
                is_at_cmd = false;
                continue;
            }
            if (ctrl__is_kw_at(s, i, "esac"))
            {
                if (top > 1 && blk[top - 1] != 4)
                    top--;
                i += 3;
                is_at_cmd = false;
                continue;
            }
            if (ctrl__is_kw_at(s, i, "then") || ctrl__is_kw_at(s, i, "else") || ctrl__is_kw_at(s, i, "elif") || ctrl__is_kw_at(s, i, "do") || ctrl__is_kw_at(s, i, "if") || ctrl__is_kw_at(s, i, "while") || ctrl__is_kw_at(s, i, "until"))
            {
                while (s[i + 1] && !ctrl__is_kw_delim(s[i + 1]))
                    i++;
                is_at_cmd = true;
                continue;
            }
        }
        is_at_cmd = false;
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
int shell__find_brace_end(const char *s, int start)
{
    int depth = 1;
    for (int i = start; s[i]; i++)
    {
        if (s[i] == '\\' && s[i + 1])
        {
            i++;
            continue;
        }
        if (s[i] == '\'')
        {
            i++;
            while (s[i] && s[i] != '\'')
                i++;
            if (!s[i])
                return -1;
            continue;
        }
        if (s[i] == '"')
        {
            i = shell__skip_double_quote(s, i);
            if (!s[i])
                return -1;
            continue;
        }
        if (s[i] == '`')
        {
            i = skip_backtick(s, i);
            if (!s[i])
                return -1;
            continue;
        }
        if (s[i] == '$' && s[i + 1] == '(' && s[i + 2] == '(')
        {
            int e = shell__find_arith_end(s, i + 3);
            if (e >= 0)
            {
                i = e + 1;
                continue;
            }
        }
        if (s[i] == '$' && s[i + 1] == '(')
        {
            int e = shell__find_cmdsub_end(s, i + 2);
            if (e >= 0)
            {
                i = e;
                continue;
            }
        }
        if (s[i] == '$' && s[i + 1] == '{')
        {
            depth++;
            i++;
            continue;
        }
        if (s[i] == '}')
        {
            depth--;
            if (depth == 0)
                return i;
        }
    }
    return -1;
}
int shell__find_arith_end(const char *s, int start)
{
    int depth = 2;
    for (int i = start; s[i]; i++)
    {
        if (s[i] == '\\' && s[i + 1])
        {
            i++;
            continue;
        }
        if (s[i] == '\'')
        {
            i++;
            while (s[i] && s[i] != '\'')
                i++;
            if (!s[i])
                return -1;
            continue;
        }
        if (s[i] == '"')
        {
            i = shell__skip_double_quote(s, i);
            if (!s[i])
                return -1;
            continue;
        }
        if (s[i] == '`')
        {
            i = skip_backtick(s, i);
            if (!s[i])
                return -1;
            continue;
        }
        if (s[i] == '$' && s[i + 1] == '(' && s[i + 2] == '(')
        {
            int e = shell__find_arith_end(s, i + 3);
            if (e >= 0)
            {
                i = e + 1;
                continue;
            }
        }
        if (s[i] == '$' && s[i + 1] == '(')
        {
            int e = shell__find_cmdsub_end(s, i + 2);
            if (e >= 0)
            {
                i = e;
                continue;
            }
        }
        if (s[i] == '$' && s[i + 1] == '{')
        {
            int e = shell__find_brace_end(s, i + 2);
            if (e >= 0)
            {
                i = e;
                continue;
            }
        }
        if (s[i] == '(')
        {
            depth++;
        }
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
            if ((c == '"' || c == '\\' || c == '\'' || c == '$' || c == '`') &&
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
        bool should_esc = (c == '\\' || c == '"' || c == '\'' || c == '$' || c == '`' || c == ' ' || c == '\t' || c == '\n');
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
    if (expr[0] == '?' || expr[0] == '$' || expr[0] == '!' || expr[0] == '#' || expr[0] == '@' || expr[0] == '*' || expr[0] == '-')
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
    else if (strcmp(varname, "!") == 0)
    {
        if (shell_last_bg_pid__ > 0)
            snprintf(num_tmp, sizeof(num_tmp), "%d", shell_last_bg_pid__);
        else
            num_tmp[0] = '\0';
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
        bool should_eval_word = (*op == '+') ? !is_unset : is_unset;
        if (!should_eval_word)
        {
            if (*op != '+')
                expand__append_str(out_buf, out_o, max_out, val);
            return;
        }
        char *word_exp = (char *)malloc(SHELL_LINE_MAX);
        if (!word_exp)
            return;
        shell__expand_word(op + 1, word_exp, SHELL_LINE_MAX);
        if (*op == '-')
        {
            expand__append_str(out_buf, out_o, max_out, word_exp);
        }
        else if (*op == '=')
        {
            if (varname[0])
            {
                if (shell__is_readonly(varname))
                {
                    fprintf(stderr, "sh: %s: is read only\n", varname);
                    if (!is_shell_interactive__)
                    {
                        has_shell_exit__ = true;
                        shell_exit_code__ = 1;
                    }
                }
                else
                {
                    setenv(varname, word_exp, 1);
                    expand__append_str(out_buf, out_o, max_out, word_exp);
                }
            }
        }
        else if (*op == '?')
        {
            fprintf(stderr, "sh: %s: %s\n", varname, word_exp[0] ? word_exp : "parameter null or not set");
            if (!is_shell_interactive__)
            {
                has_shell_exit__ = true;
                shell_exit_code__ = 1;
            }
        }
        else
        {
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
        char pat[4096];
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
        if (in[i] == '$' && in[i + 1] == '{')
        {
            int bend = shell__find_brace_end(in, i + 2);
            if (bend >= 0)
            {
                int copy_end = bend + 1;
                while (i < copy_end && o < max_out - 1)
                    out_buf[o++] = in[i++];
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '(' && in[i + 2] == '(')
        {
            int aend = shell__find_arith_end(in, i + 3);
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
            int end = shell__find_cmdsub_end(in, i + 2);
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
                        if (in[k] == '\\' && (in[k + 1] == '`' || in[k + 1] == '\\' || in[k + 1] == '$' || (is_in_double && in[k + 1] == '"')))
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
            if (in[i + 1] == '$')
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
        if (is_in_double && in[i] == '\\' && (in[i + 1] == '"' || in[i + 1] == '\\' || in[i + 1] == '$' || in[i + 1] == '`'))
        {
            if (in[i + 1] == '$')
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
            int aend = shell__find_arith_end(in, i + 3);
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
            int end = shell__find_cmdsub_end(in, i + 2);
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
            int end = skip_backtick(in, i);
            if (in[end] == '`')
            {
                int slen = end - (i + 1);
                char *subcmd = (char *)malloc((usize)slen + 1);
                if (subcmd)
                {
                    int p = 0;
                    for (int k = i + 1; k < end; k++)
                    {
                        if (in[k] == '\\' && (in[k + 1] == '`' || in[k + 1] == '\\' || in[k + 1] == '$' || (is_in_double && in[k + 1] == '"')))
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
        else if (in[i] == '$' && in[i + 1] == '!')
        {
            if (shell_last_bg_pid__ > 0)
                expand__append_int(out_buf, &o, max_out, shell_last_bg_pid__);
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
            int end = shell__find_brace_end(in, i + 2);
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
            int aend = shell__find_arith_end(in, i + 3);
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
            int end = shell__find_cmdsub_end(in, i + 2);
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
        else if (in[i] == '$' && in[i + 1] == '!')
        {
            if (shell_last_bg_pid__ > 0)
                expand__append_int(out_buf, &o, max_out, shell_last_bg_pid__);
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
            int end = shell__find_brace_end(in, i + 2);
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
            int aend = shell__find_arith_end(in, i + 3);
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
            int end = shell__find_cmdsub_end(in, i + 2);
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
        else if (in[i] == '$' && in[i + 1] == '!')
        {
            if (shell_last_bg_pid__ > 0)
                expand__append_int(out_buf, &o, max_out, shell_last_bg_pid__);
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
            int end = shell__find_brace_end(in, i + 2);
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
static bool is_brace_int_token(const char *s, int len, i64 *out_val, int *out_pad)
{
    if (!s || len <= 0 || len > 18)
        return false;
    int idx = 0;
    bool is_neg = false;
    if (s[0] == '-' || s[0] == '+')
    {
        is_neg = (s[0] == '-');
        idx = 1;
        if (idx >= len)
            return false;
    }
    int dstart = idx;
    i64 val = 0;
    while (idx < len)
    {
        if (s[idx] < '0' || s[idx] > '9')
            return false;
        val = val * 10 + (s[idx] - '0');
        idx++;
    }
    int digits = len - dstart;
    *out_pad = (digits > 1 && s[dstart] == '0') ? digits : 0;
    *out_val = is_neg ? -val : val;
    return true;
}
static void expand_brace_word(const char *word, char *out_buf, int *out_o, int max_out, int depth, int *out_items)
{
    if (!word || *out_o >= max_out - 1 || depth > 32 || *out_items >= 32768)
        return;
    int wlen = (int)strlen(word);
    int open_pos = -1;
    int close_pos = -1;
    bool has_top_comma = false;
    for (int i = 0; i < wlen; i++)
    {
        if (word[i] == '\\' && i + 1 < wlen)
        {
            i++;
            continue;
        }
        if (word[i] == '\'')
        {
            i++;
            while (i < wlen && word[i] != '\'')
                i++;
            continue;
        }
        if (word[i] == '"')
        {
            i = shell__skip_double_quote(word, i);
            continue;
        }
        if (word[i] == '`')
        {
            i = skip_backtick(word, i);
            continue;
        }
        if (word[i] == '$' && i + 1 < wlen && word[i + 1] == '{')
        {
            int e = shell__find_brace_end(word, i + 2);
            if (e >= 0)
                i = e;
            continue;
        }
        if (word[i] == '$' && i + 1 < wlen && word[i + 1] == '(')
        {
            int e = (i + 2 < wlen && word[i + 2] == '(') ? shell__find_arith_end(word, i + 3) + 1 : shell__find_cmdsub_end(word, i + 2);
            if (e >= i)
                i = e;
            continue;
        }
        if (word[i] == '{')
        {
            int bdepth = 1;
            int commas = 0;
            int cpos = -1;
            for (int j = i + 1; j < wlen; j++)
            {
                if (word[j] == '\\' && j + 1 < wlen)
                {
                    j++;
                    continue;
                }
                if (word[j] == '\'')
                {
                    j++;
                    while (j < wlen && word[j] != '\'')
                        j++;
                    continue;
                }
                if (word[j] == '"')
                {
                    j = shell__skip_double_quote(word, j);
                    continue;
                }
                if (word[j] == '$' && j + 1 < wlen && word[j + 1] == '{')
                {
                    int e = shell__find_brace_end(word, j + 2);
                    if (e >= 0)
                        j = e;
                    continue;
                }
                if (word[j] == '$' && j + 1 < wlen && word[j + 1] == '(')
                {
                    int e = (j + 2 < wlen && word[j + 2] == '(') ? shell__find_arith_end(word, j + 3) + 1 : shell__find_cmdsub_end(word, j + 2);
                    if (e >= j)
                        j = e;
                    continue;
                }
                if (word[j] == '{')
                    bdepth++;
                else if (word[j] == '}')
                {
                    bdepth--;
                    if (bdepth == 0)
                    {
                        cpos = j;
                        break;
                    }
                }
                else if (bdepth == 1 && word[j] == ',')
                {
                    commas++;
                }
            }
            if (cpos > i + 1)
            {
                bool is_range = false;
                if (commas == 0)
                {
                    for (int k = i + 1; k + 1 < cpos; k++)
                    {
                        if (word[k] == '.' && word[k + 1] == '.')
                        {
                            is_range = true;
                            break;
                        }
                    }
                }
                if (commas > 0 || is_range)
                {
                    open_pos = i;
                    close_pos = cpos;
                    has_top_comma = (commas > 0);
                    break;
                }
            }
        }
    }
    if (open_pos < 0 || close_pos < 0)
    {
        if (*out_items > 0 && *out_o < max_out - 1)
            out_buf[(*out_o)++] = ' ';
        expand__append_str(out_buf, out_o, max_out, word);
        (*out_items)++;
        return;
    }
    int pre_len = open_pos;
    const char *suf = word + close_pos + 1;
    int suf_len = wlen - (close_pos + 1);
    char *cand = (char *)malloc((usize)wlen + 64);
    if (!cand)
        return;
    if (has_top_comma)
    {
        int seg_start = open_pos + 1;
        int bdepth = 0;
        for (int j = open_pos + 1; j <= close_pos; j++)
        {
            if (j < close_pos && word[j] == '\\' && j + 1 < close_pos)
            {
                j++;
                continue;
            }
            if (j < close_pos && word[j] == '\'')
            {
                j++;
                while (j < close_pos && word[j] != '\'')
                    j++;
                continue;
            }
            if (j < close_pos && word[j] == '"')
            {
                j = shell__skip_double_quote(word, j);
                if (j > close_pos)
                    j = close_pos;
                continue;
            }
            if (j < close_pos && word[j] == '{')
                bdepth++;
            else if (j < close_pos && word[j] == '}' && bdepth > 0)
                bdepth--;
            if (j == close_pos || (bdepth == 0 && word[j] == ','))
            {
                int slen = j - seg_start;
                if (pre_len + slen + suf_len < wlen + 63)
                {
                    memcpy(cand, word, (usize)pre_len);
                    if (slen > 0)
                        memcpy(cand + pre_len, word + seg_start, (usize)slen);
                    memcpy(cand + pre_len + slen, suf, (usize)suf_len + 1);
                    expand_brace_word(cand, out_buf, out_o, max_out, depth + 1, out_items);
                }
                seg_start = j + 1;
                if (*out_items >= 32768)
                    break;
            }
        }
        free(cand);
        return;
    }
    int inner_len = close_pos - (open_pos + 1);
    const char *inner = word + open_pos + 1;
    int d1 = -1;
    int d2 = -1;
    for (int k = 0; k + 1 < inner_len; k++)
    {
        if (inner[k] == '.' && inner[k + 1] == '.')
        {
            if (d1 < 0)
                d1 = k;
            else if (d2 < 0)
                d2 = k;
            k++;
        }
    }
    i64 v_start = 0;
    i64 v_end = 0;
    i64 v_step = 1;
    int pad1 = 0;
    int pad2 = 0;
    int pad_step = 0;
    bool is_num_range = false;
    bool is_chr_range = false;
    if (d1 > 0)
    {
        int end_off = d1 + 2;
        int end_len = (d2 > end_off) ? (d2 - end_off) : (inner_len - end_off);
        bool step_ok = true;
        if (d2 > end_off)
            step_ok = is_brace_int_token(inner + d2 + 2, inner_len - (d2 + 2), &v_step, &pad_step) && v_step != 0;
        if (step_ok && is_brace_int_token(inner, d1, &v_start, &pad1) &&
            is_brace_int_token(inner + end_off, end_len, &v_end, &pad2))
        {
            is_num_range = true;
        }
        else if (step_ok && d1 == 1 && end_len == 1 && ((inner[0] >= 'a' && inner[0] <= 'z' && inner[end_off] >= 'a' && inner[end_off] <= 'z') || (inner[0] >= 'A' && inner[0] <= 'Z' && inner[end_off] >= 'A' && inner[end_off] <= 'Z')))
        {
            v_start = (u8)inner[0];
            v_end = (u8)inner[end_off];
            is_chr_range = true;
        }
    }
    if (!is_num_range && !is_chr_range)
    {
        free(cand);
        if (*out_items > 0 && *out_o < max_out - 1)
            out_buf[(*out_o)++] = ' ';
        expand__append_str(out_buf, out_o, max_out, word);
        (*out_items)++;
        return;
    }
    i64 step = (v_step < 0) ? -v_step : v_step;
    if (v_start > v_end)
        step = -step;
    int pad_w = (pad1 > pad2) ? pad1 : pad2;
    int emitted = 0;
    for (i64 cur = v_start; (step > 0 ? cur <= v_end : cur >= v_end) && emitted < 16384 && *out_items < 32768; cur += step, emitted++)
    {
        char piece[32];
        int plen = 0;
        if (is_chr_range)
        {
            piece[0] = (char)cur;
            piece[1] = '\0';
            plen = 1;
        }
        else if (pad_w > 0 && cur >= 0)
        {
            plen = snprintf(piece, sizeof(piece), "%0*lld", pad_w, (long long)cur);
        }
        else
        {
            plen = snprintf(piece, sizeof(piece), "%lld", (long long)cur);
        }
        if (plen > 0 && pre_len + plen + suf_len < wlen + 63)
        {
            memcpy(cand, word, (usize)pre_len);
            memcpy(cand + pre_len, piece, (usize)plen);
            memcpy(cand + pre_len + plen, suf, (usize)suf_len + 1);
            expand_brace_word(cand, out_buf, out_o, max_out, depth + 1, out_items);
        }
    }
    free(cand);
}
void shell__expand_braces(const char *in, char *out_buf, int max_out)
{
    if (!out_buf || max_out <= 0)
        return;
    if (!in)
    {
        out_buf[0] = '\0';
        return;
    }
    int o = 0;
    int i = 0;
    while (in[i] && o < max_out - 1)
    {
        if (in[i] == ' ' || in[i] == '\t' || in[i] == '\n' || in[i] == SHELL_CTL_DELIM)
        {
            out_buf[o++] = in[i++];
            continue;
        }
        int start = i;
        while (in[i] && in[i] != ' ' && in[i] != '\t' && in[i] != '\n' && in[i] != SHELL_CTL_DELIM)
        {
            if (in[i] == '\\' && in[i + 1])
            {
                i += 2;
                continue;
            }
            if (in[i] == '\'')
            {
                i++;
                while (in[i] && in[i] != '\'')
                    i++;
                if (in[i] == '\'')
                    i++;
                continue;
            }
            if (in[i] == '"')
            {
                i = shell__skip_double_quote(in, i);
                if (in[i] == '"')
                    i++;
                continue;
            }
            if (in[i] == '`')
            {
                i = skip_backtick(in, i);
                if (in[i] == '`')
                    i++;
                continue;
            }
            if (in[i] == '$' && in[i + 1] == '{')
            {
                int e = shell__find_brace_end(in, i + 2);
                if (e >= 0)
                {
                    i = e + 1;
                    continue;
                }
            }
            if (in[i] == '$' && in[i + 1] == '(' && in[i + 2] == '(')
            {
                int e = shell__find_arith_end(in, i + 3);
                if (e >= 0)
                {
                    i = e + 2;
                    continue;
                }
            }
            if (in[i] == '$' && in[i + 1] == '(')
            {
                int e = shell__find_cmdsub_end(in, i + 2);
                if (e >= 0)
                {
                    i = e + 1;
                    continue;
                }
            }
            i++;
        }
        int wlen = i - start;
        char *word = (char *)malloc((usize)wlen + 1);
        if (word)
        {
            memcpy(word, in + start, (usize)wlen);
            word[wlen] = '\0';
            int items = 0;
            expand_brace_word(word, out_buf, &o, max_out, 0, &items);
            free(word);
        }
    }
    out_buf[o] = '\0';
}

// end