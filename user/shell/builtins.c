// builtins.c
// last updated: 02/12/2026
#include "shell.h"
#include <errno.h>
#include <sys/wait.h>
extern char **environ;
enum cmd_path_divisor shell_path_div__ = CMD_DIV_HYBRID;
enum cmd_path_display shell_path_disp__ = CMD_DISP_DOS;
static const char *div_to_str(enum cmd_path_divisor div)
{
    if (div == CMD_DIV_SLASH)
        return "slash";
    if (div == CMD_DIV_BACKSLASH)
        return "backslash";
    return "hybrid";
}
static const char *disp_to_str(enum cmd_path_display disp)
{
    return (disp == CMD_DISP_POSIX) ? "posix-like" : "dos-like";
}
enum cmd_path_display shell__eff_path_display(void)
{
    if (shell_posix_mode__ || shell_path_div__ == CMD_DIV_SLASH)
        return CMD_DISP_POSIX;
    if (shell_path_div__ == CMD_DIV_BACKSLASH)
        return CMD_DISP_DOS;
    return shell_path_disp__;
}
void shell__sync_path_policy_env(void)
{
    const char *ds = div_to_str(shell_path_div__);
    const char *ps = disp_to_str(shell__eff_path_display());
    setenv("TRIESTA_PATH_DIVISOR", ds, 1);
    setenv("TRIESTA_PATH_DISPLAY", ps, 1);
}
bool shell__set_path_divisor(const char *val)
{
    enum cmd_path_divisor parsed = CMD_DIV_HYBRID;
    if (!cmd__parse_path_divisor(val, &parsed))
    {
        fprintf(stderr, "shell: invalid path_divisor '%s' (expected slash, backslash, or hybrid)\n", val ? val : "");
        return false;
    }
    shell_path_div__ = parsed;
    setenv("path_divisor", div_to_str(parsed), 1);
    shell__sync_path_policy_env();
    return true;
}
bool shell__set_path_display(const char *val)
{
    enum cmd_path_display parsed = CMD_DISP_DOS;
    if (!cmd__parse_path_display(val, &parsed))
    {
        fprintf(stderr, "shell: invalid path_display '%s' (expected dos-like or posix-like)\n", val ? val : "");
        return false;
    }
    shell_path_disp__ = parsed;
    setenv("path_display", disp_to_str(parsed), 1);
    shell__sync_path_policy_env();
    return true;
}
bool shell__apply_policy_var(const char *name, const char *val, bool *out_handled)
{
    if (out_handled)
        *out_handled = false;
    if (!name)
        return true;
    if (strcmp(name, "path_divisor") == 0 || strcmp(name, "TRIESTA_PATH_DIVISOR") == 0)
    {
        if (out_handled)
            *out_handled = true;
        return shell__set_path_divisor(val);
    }
    if (strcmp(name, "path_display") == 0 || strcmp(name, "TRIESTA_PATH_DISPLAY") == 0)
    {
        if (out_handled)
            *out_handled = true;
        return shell__set_path_display(val);
    }
    return true;
}
void shell__fmt_prompt(char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
        return;
    bool is_root = (geteuid() == 0);
    char cwd[256];
    if (shell__eff_path_display() == CMD_DISP_POSIX)
    {
        if (!getcwd(cwd, sizeof(cwd)) || cwd[0] == '\0')
            snprintf(cwd, sizeof(cwd), "/");
        snprintf(out_buf, cap, "%s%s", is_root ? ":" : "", cwd);
    }
    else
    {
        if (!__triesta_getcwd_win(cwd, sizeof(cwd)) || cwd[0] == '\0')
            snprintf(cwd, sizeof(cwd), "C:\\");
        snprintf(out_buf, cap, "%s%s", is_root ? "#" : "", cwd);
    }
}
struct shell_alias_ent
{
    char name_[64];
    char val_[256];
};
static struct shell_alias_ent alias_table__[SHELL_MAX_ALIASES];
static int alias_cnt__ = 0;
#define DIR_STACK_MAX 32
static char dir_stack__[DIR_STACK_MAX][256];
static int dir_stack_cnt__ = 0;
void shell__sync_cwd(void)
{
    char cwd[256];
    if (getcwd(cwd, sizeof(cwd)))
        setenv("PWD", cwd, 1);
}
static int builtin__chdir(const char *target)
{
    char old_cwd[256];
    bool had_old = (getcwd(old_cwd, sizeof(old_cwd)) != NULL);
    if (chdir(target) != 0)
    {
        fprintf(stderr, "%s\n\n", shell__win_err_msg(errno, true));
        return 1;
    }
    if (had_old)
        setenv("OLDPWD", old_cwd, 1);
    shell__sync_cwd();
    return 0;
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
static bool is_valid_alias_name(const char *s)
{
    if (!s || !s[0])
        return false;
    for (int i = 0; s[i]; i++)
    {
        unsigned char c = (unsigned char)s[i];
        if (c <= ' ' || c == '=' || c == '/' || c == '\\' || c == '\'' || c == '"')
            return false;
    }
    return true;
}
bool alias__set(const char *name, const char *val)
{
    if (!is_valid_alias_name(name) || !val)
        return false;
    for (int i = 0; i < alias_cnt__; i++)
    {
        if (strcmp(alias_table__[i].name_, name) == 0)
        {
            snprintf(alias_table__[i].val_, sizeof(alias_table__[i].val_), "%s", val);
            return true;
        }
    }
    if (alias_cnt__ >= SHELL_MAX_ALIASES)
        return false;
    snprintf(alias_table__[alias_cnt__].name_, sizeof(alias_table__[alias_cnt__].name_), "%s", name);
    snprintf(alias_table__[alias_cnt__].val_, sizeof(alias_table__[alias_cnt__].val_), "%s", val);
    alias_cnt__++;
    return true;
}
bool alias__unset(const char *name)
{
    if (!name || !name[0])
        return false;
    for (int i = 0; i < alias_cnt__; i++)
    {
        if (strcmp(alias_table__[i].name_, name) == 0)
        {
            for (int j = i + 1; j < alias_cnt__; j++)
                alias_table__[j - 1] = alias_table__[j];
            alias_cnt__--;
            return true;
        }
    }
    return false;
}
void alias__unset_all(void)
{
    alias_cnt__ = 0;
}
const char *alias__lookup(const char *name)
{
    if (!name || !name[0])
        return NULL;
    for (int i = 0; i < alias_cnt__; i++)
    {
        if (strcmp(alias_table__[i].name_, name) == 0)
            return alias_table__[i].val_;
    }
    return NULL;
}
int alias__count(void)
{
    return alias_cnt__;
}
void alias__entry(int idx, const char **out_name, const char **out_val)
{
    if (idx < 0 || idx >= alias_cnt__)
        return;
    if (out_name)
        *out_name = alias_table__[idx].name_;
    if (out_val)
        *out_val = alias_table__[idx].val_;
}
static void rc__try_source(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd >= 0)
    {
        close(fd);
        shell__exec_script(path);
    }
}
void shell__source_rc(bool include_user)
{
    rc__try_source("/System/Configuration/shellrc");
    if (!include_user)
        return;
    const char *home = getenv("HOME");
    if (home && home[0])
    {
        char rc_path[256];
        usize hl = strlen(home);
        const char *sep = (hl > 0 && (home[hl - 1] == '/' || home[hl - 1] == '\\')) ? "" : "/";
        snprintf(rc_path, sizeof(rc_path), "%s%s.shellrc", home, sep);
        rc__try_source(rc_path);
    }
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
static const char *expand__lookup_param(const char *name)
{
    if (!name || !name[0])
        return NULL;
    if (name[1] == '\0')
    {
        if (name[0] == '0')
            return shell_arg0__;
        if (name[0] >= '1' && name[0] <= '9')
        {
            int idx = name[0] - '1';
            return (idx < shell_pos_argc__ && shell_pos_argv__) ? shell_pos_argv__[idx] : NULL;
        }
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
static void expand__brace_expr(const char *expr, char *out_buf, int *out_o, int max_out)
{
    if (expr[0] == '#' && expr[1] != '\0')
    {
        if ((expr[1] == '@' || expr[1] == '*') && expr[2] == '\0')
        {
            expand__append_int(out_buf, out_o, max_out, shell_pos_argc__);
            return;
        }
        const char *v = expand__lookup_param(expr + 1);
        expand__append_int(out_buf, out_o, max_out, v ? (int)strlen(v) : 0);
        return;
    }
    int k = 0;
    if (expr[0] == '?' || expr[0] == '$' || expr[0] == '#' || expr[0] == '@' || expr[0] == '*' || (expr[0] >= '0' && expr[0] <= '9'))
        k = 1;
    else
    {
        while (is_ident_char(expr[k]))
            k++;
    }
    char varname[64];
    int vlen = (k < 63) ? k : 63;
    memcpy(varname, expr, (usize)vlen);
    varname[vlen] = '\0';
    const char *val = NULL;
    char num_tmp[32];
    if (strcmp(varname, "?") == 0)
    {
        snprintf(num_tmp, sizeof(num_tmp), "%d", shell_last_exit__);
        val = num_tmp;
    }
    else if (strcmp(varname, "$") == 0)
    {
        snprintf(num_tmp, sizeof(num_tmp), "%d", (int)getpid());
        val = num_tmp;
    }
    else if (strcmp(varname, "#") == 0)
    {
        snprintf(num_tmp, sizeof(num_tmp), "%d", shell_pos_argc__);
        val = num_tmp;
    }
    else
    {
        val = expand__lookup_param(varname);
    }
    const char *op = expr + k;
    if (*op == '\0')
    {
        expand__append_str(out_buf, out_o, max_out, val);
        return;
    }
    bool check_empty = (*op == ':');
    if (check_empty)
        op++;
    bool is_unset = (val == NULL) || (check_empty && val[0] == '\0');
    if (*op == '-' || *op == '=' || *op == '+')
    {
        char word_exp[1024];
        shell__expand_vars(op + 1, word_exp, (int)sizeof(word_exp));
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
        else
        {
            if (!is_unset)
                expand__append_str(out_buf, out_o, max_out, word_exp);
        }
        return;
    }
    if (!check_empty && (*op == '%' || *op == '#'))
    {
        if (!val)
            return;
        bool is_suffix = (*op == '%');
        bool is_longest = (op[1] == *op);
        const char *pat_raw = op + (is_longest ? 2 : 1);
        char pat[256];
        shell__expand_vars(pat_raw, pat, (int)sizeof(pat));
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
            char tmp[1024];
            if (is_longest)
            {
                for (int p = len; p >= 0; p--)
                {
                    int cl = (p < (int)sizeof(tmp) - 1) ? p : (int)sizeof(tmp) - 1;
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
                    int cl = (p < (int)sizeof(tmp) - 1) ? p : (int)sizeof(tmp) - 1;
                    memcpy(tmp, val, (usize)cl);
                    tmp[cl] = '\0';
                    if (is_glob_match(pat, tmp))
                    {
                        start_keep = p;
                        break;
                    }
                }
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
    int pid = fork();
    if (pid < 0)
    {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }
    if (pid == 0)
    {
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
    while (*out_o > start_o && (out_buf[*out_o - 1] == '\n' || out_buf[*out_o - 1] == '\r'))
        (*out_o)--;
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
    bool in_single = false;
    bool in_double = false;
    while (in[i] && o < max_out - 1)
    {
        if (!in_double && in[i] == '\'')
        {
            in_single = !in_single;
            out_buf[o++] = in[i++];
            continue;
        }
        if (!in_single && in[i] == '"')
        {
            in_double = !in_double;
            out_buf[o++] = in[i++];
            continue;
        }
        if (in_single)
        {
            out_buf[o++] = in[i++];
            continue;
        }
        if (in[i] == '\\' && (in[i + 1] == '$' || in[i + 1] == '`'))
        {
            out_buf[o++] = in[i++];
            if (o < max_out - 1)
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
    bool in_single = false;
    bool in_double = false;
    while (in[i] && o < max_out - 1)
    {
        if (!in_double && in[i] == '\'')
        {
            in_single = !in_single;
            out_buf[o++] = in[i++];
            continue;
        }
        if (!in_single && in[i] == '"')
        {
            in_double = !in_double;
            out_buf[o++] = in[i++];
            continue;
        }
        if (in_single)
        {
            out_buf[o++] = in[i++];
            continue;
        }
        if (in[i] == '\\' && (in[i + 1] == '$' || in[i + 1] == '%'))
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
                char raw[512];
                char exp_expr[512];
                int alen = aend - (i + 3);
                if (alen >= (int)sizeof(raw))
                    alen = (int)sizeof(raw) - 1;
                memcpy(raw, in + i + 3, (usize)alen);
                raw[alen] = '\0';
                shell__expand_vars(raw, exp_expr, (int)sizeof(exp_expr));
                expand__append_i64(out_buf, &o, max_out, shell__eval_arith(exp_expr));
                i = aend + 2;
                continue;
            }
        }
        if (in[i] == '$' && in[i + 1] == '?')
        {
            expand__append_int(out_buf, &o, max_out, shell_last_exit__);
            i += 2;
        }
        else if (in[i] == '%' && strncmp(&in[i], "%ERRORLEVEL%", 12) == 0)
        {
            expand__append_int(out_buf, &o, max_out, shell_last_exit__);
            i += 12;
        }
        else if (in[i] == '$' && in[i + 1] == '$')
        {
            expand__append_int(out_buf, &o, max_out, (int)getpid());
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '#')
        {
            expand__append_int(out_buf, &o, max_out, shell_pos_argc__);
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
            expand__append_str(out_buf, &o, max_out, expand__lookup_param(nm));
            i += 2;
        }
        else if (in[i] == '$' && in[i + 1] == '{')
        {
            int end = expand__find_brace_end(in, i + 2);
            if (end >= 0)
            {
                char expr[1024];
                int elen = end - (i + 2);
                if (elen >= (int)sizeof(expr))
                    elen = (int)sizeof(expr) - 1;
                memcpy(expr, in + i + 2, (usize)elen);
                expr[elen] = '\0';
                expand__brace_expr(expr, out_buf, &o, max_out);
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
            char varname[64];
            int vlen = end - start;
            if (vlen > 63)
                vlen = 63;
            strncpy(varname, &in[start], (usize)vlen);
            varname[vlen] = '\0';
            expand__append_str(out_buf, &o, max_out, getenv(varname));
            i = end;
        }
        else if (in[i] == '%' && is_ident_start(in[i + 1]))
        {
            int start = i + 1;
            int end = start;
            while (is_ident_char(in[end]))
                end++;
            if (in[end] == '%')
            {
                char varname[64];
                int vlen = end - start;
                if (vlen > 63)
                    vlen = 63;
                strncpy(varname, &in[start], (usize)vlen);
                varname[vlen] = '\0';
                expand__append_str(out_buf, &o, max_out, getenv(varname));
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
static bool builtin__set_env_assign(char *arg)
{
    char *eq = strchr(arg, '=');
    if (!eq)
        return true;
    *eq = '\0';
    char *val = eq + 1;
    if (val[0] == '"')
    {
        val++;
        int vlen = (int)strlen(val);
        if (vlen > 0 && val[vlen - 1] == '"')
            val[vlen - 1] = '\0';
    }
    bool handled = false;
    bool ok = shell__apply_policy_var(arg, val, &handled);
    if (handled)
        return ok;
    setenv(arg, val, 1);
    return true;
}
static bool is_drive_switch_cmd(const char *s, char *out_canon, usize cap)
{
    if (!s || !out_canon || cap < 4)
        return false;
    usize len = strlen(s);
    if (len < 2 || len > 10 || s[len - 1] != ':')
        return false;
    if (len == 2 && ((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z')))
    {
        char d = (s[0] >= 'a' && s[0] <= 'z') ? (char)(s[0] - 32) : s[0];
        out_canon[0] = d;
        out_canon[1] = ':';
        out_canon[2] = '\0';
        return true;
    }
    if (s[0] == '_' && s[1] >= '2' && s[1] <= '9')
    {
        usize i = 1;
        while (i < len - 2 && s[i] >= '0' && s[i] <= '9')
            i++;
        if (i == len - 2 && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z')))
        {
            for (usize k = 0; k < i; k++)
                out_canon[k] = s[k];
            out_canon[i] = (s[i] >= 'a' && s[i] <= 'z') ? (char)(s[i] - 32) : s[i];
            out_canon[i + 1] = ':';
            out_canon[i + 2] = '\0';
            return true;
        }
    }
    return false;
}
bool shell__try_builtin(char *input, int *out_exit_code)
{
    if (!input || !out_exit_code)
        return false;
    char drv_label[12];
    if (is_drive_switch_cmd(input, drv_label, sizeof(drv_label)))
    {
        char target[16];
        snprintf(target, sizeof(target), "%s\\", drv_label);
        if (builtin__chdir(target) != 0)
        {
            fprintf(stderr, "The system cannot find the drive specified.\n\n");
            *out_exit_code = 1;
        }
        else
        {
            *out_exit_code = 0;
        }
        return true;
    }
    if (has_prefix(input, "cls ") || has_prefix(input, "clear "))
    {
        const char *arg = input + (has_prefix(input, "clear ") ? 6 : 4);
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"cls", "clear"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"cls", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
    }
    if (strcmp(input, "cls") == 0 || strcmp(input, "clear") == 0)
    {
        printf("\033[H\033[2J\033[3J");
        fflush(stdout);
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "cd") == 0 || strcmp(input, "chdir") == 0)
    {
        if (shell_posix_mode__ || shell_path_div__ == CMD_DIV_SLASH)
        {
            const char *home = getenv("HOME");
            *out_exit_code = (home && home[0]) ? builtin__chdir(home) : 0;
            return true;
        }
        char cwd[256];
        if (cmd__fmt_cwd(cwd, sizeof(cwd)))
            printf("%s\n", cwd);
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "cd..") == 0 || strcmp(input, "chdir..") == 0)
    {
        *out_exit_code = builtin__chdir("..");
        return true;
    }
    if (strcmp(input, "cd\\") == 0)
    {
        *out_exit_code = builtin__chdir("\\");
        return true;
    }
    if (strcmp(input, "cd/") == 0)
    {
        *out_exit_code = builtin__chdir("/");
        return true;
    }
    if (has_prefix(input, "cd ") || has_prefix(input, "chdir "))
    {
        char *path = input + (has_prefix(input, "chdir ") ? 6 : 3);
        while (*path == ' ')
            path++;
        if (is_help_flag(path))
        {
            static const char *const usage[] = {"cd [path | -]", "chdir [path | -]"};
            static const struct cmd_opt_doc opts[] = {
                {"-", "switch back to previous working directory"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"cd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(path, "-") == 0)
        {
            const char *old = getenv("OLDPWD");
            if (!old || !old[0])
            {
                fprintf(stderr, "cd: OLDPWD not set\n\n");
                *out_exit_code = 1;
                return true;
            }
            char target_old[256];
            snprintf(target_old, sizeof(target_old), "%s", old);
            *out_exit_code = builtin__chdir(target_old);
            if (*out_exit_code == 0)
            {
                char now[256];
                if (cmd__fmt_cwd(now, sizeof(now)))
                    printf("%s\n", now);
                cmd__tty_gap();
            }
            return true;
        }
        if (path[0] == '"' || path[0] == '\'')
        {
            char q = path[0];
            path++;
            int plen = (int)strlen(path);
            if (plen > 0 && path[plen - 1] == q)
                path[plen - 1] = '\0';
        }
        char target_buf[256];
        if (path[0] == '~')
        {
            const char *home = getenv("HOME");
            if (!home || !*home)
                home = "C:\\Users\\User";
            if (path[1] == '\0')
                snprintf(target_buf, sizeof(target_buf), "%s", home);
            else if (path[1] == '/' || path[1] == '\\')
                snprintf(target_buf, sizeof(target_buf), "%s%s", home, path + 1);
            else
                snprintf(target_buf, sizeof(target_buf), "%s", path);
            path = target_buf;
        }
        int plen = (int)strlen(path);
        while (plen > 1 &&
               (path[plen - 1] == '/' || path[plen - 1] == '\\'))
        {
            if (plen == 3 && path[1] == ':')
                break;
            path[--plen] = '\0';
        }
        *out_exit_code = builtin__chdir(path);
        return true;
    }
    if (has_prefix(input, "exit ") || has_prefix(input, "quit "))
    {
        const char *arg = input + 5;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"exit [code]", "quit [code]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"exit", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
    }
    if (strcmp(input, "return") == 0 || has_prefix(input, "return ") || has_prefix(input, "return\t"))
    {
        const char *arg = input + 6;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        int code = shell_last_exit__;
        if (*arg)
            code = (int)(strtol(arg, NULL, 10) & 0xFF);
        shell_func_returning__ = true;
        shell_func_retcode__ = code;
        *out_exit_code = code;
        return true;
    }
    if (has_prefix(input, "local "))
    {
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(128 * sizeof(char *));
        if (abuf && av)
        {
            int ac = shell__split_argv(input + 6, abuf, SHELL_LINE_MAX, av, 128);
            for (int k = 0; k < ac; k++)
            {
                if (strchr(av[k], '='))
                    builtin__set_env_assign(av[k]);
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = 0;
        return true;
    }
    if ((strncmp(input, "exit", 4) == 0 &&
         (input[4] == '\0' || input[4] == ' ' || input[4] == '\t')) ||
        (strncmp(input, "quit", 4) == 0 &&
         (input[4] == '\0' || input[4] == ' ' || input[4] == '\t')))
    {
        const char *arg = input + 4;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        int code = 0;
        if (*arg != '\0')
        {
            char *endp = NULL;
            long val = strtol(arg, &endp, 10);
            while (*endp == ' ' || *endp == '\t')
                endp++;
            if (*endp == '\0')
            {
                code = (int)(val & 0xFF);
            }
            else
            {
                fprintf(stderr, "The syntax of the command is incorrect.\n\n");
                *out_exit_code = 2;
                return true;
            }
        }
        has_shell_exit__ = true;
        shell_exit_code__ = code;
        *out_exit_code = 999;
        return true;
    }
    if (strcmp(input, "poweroff") == 0 || strcmp(input, "shutdown") == 0 ||
        has_prefix(input, "poweroff ") ||
        has_prefix(input, "shutdown ") ||
        strcmp(input, "reboot") == 0 || has_prefix(input, "reboot "))
    {
        if ((cmd__allow_slash_flags() && strstr(input, "/?")) || strstr(input, "-h") ||
            strstr(input, "--help"))
        {
            static const char *const usage[] = {"shutdown [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-s, /s, --poweroff", "power off the system"},
                {"-r, /r, --reboot", "reboot the system"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"shutdown", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        bool is_reboot = has_prefix(input, "reboot") || (cmd__allow_slash_flags() && strstr(input, "/r") != NULL) || strstr(input, "-r") != NULL;
        printf(is_reboot ? "Restarting TriestaOS...\n" : "Shutting down TriestaOS...\n");
        if (cmd__request_power_state(is_reboot) < 0)
        {
            fprintf(stderr, "%s: Access is denied.\n\n", is_reboot ? "reboot" : "shutdown");
            *out_exit_code = 1;
            return true;
        }
        *out_exit_code = 999;
        return true;
    }
    if (strcmp(input, "null") == 0 || strcmp(input, "true") == 0 || has_prefix(input, "true ") ||
        strcmp(input, ":") == 0 || has_prefix(input, ": "))
    {
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "false") == 0 || has_prefix(input, "false "))
    {
        *out_exit_code = 1;
        return true;
    }
    if (strcmp(input, "break") == 0 || has_prefix(input, "break "))
    {
        shell_loop_ctrl__ = 1;
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "continue") == 0 || has_prefix(input, "continue "))
    {
        shell_loop_ctrl__ = 2;
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "shift") == 0 || has_prefix(input, "shift "))
    {
        int n = 1;
        if (has_prefix(input, "shift "))
            n = atoi(input + 6);
        if (n < 0 || n > shell_pos_argc__)
        {
            *out_exit_code = 1;
            return true;
        }
        shell_pos_argv__ += n;
        shell_pos_argc__ -= n;
        *out_exit_code = 0;
        return true;
    }
    if (has_prefix(input, "eval "))
    {
        char *rest = input + 5;
        while (*rest == ' ' || *rest == '\t')
            rest++;
        *out_exit_code = shell__exec_posix_block(rest);
        return true;
    }
    if (has_prefix(input, "echo ") || strcmp(input, "echo") == 0)
    {
        if (strcmp(input, "echo") == 0)
        {
            putchar('\n');
            *out_exit_code = 0;
            return true;
        }
        char *arg_buf = (char *)malloc(SHELL_LINE_MAX);
        char **argv = (char **)malloc(256 * sizeof(char *));
        if (!arg_buf || !argv)
        {
            free(arg_buf);
            free(argv);
            *out_exit_code = 1;
            return true;
        }
        int argc = shell__split_argv(input, arg_buf, SHELL_LINE_MAX, argv, 256);
        bool no_nl = false;
        bool interp = false;
        int start = 1;
        while (start < argc && argv[start][0] == '-' && argv[start][1] != '\0')
        {
            bool valid = true;
            for (int k = 1; argv[start][k]; k++)
            {
                char c = argv[start][k];
                if (c != 'n' && c != 'e' && c != 'E')
                {
                    valid = false;
                    break;
                }
            }
            if (!valid)
                break;
            for (int k = 1; argv[start][k]; k++)
            {
                if (argv[start][k] == 'n')
                    no_nl = true;
                else if (argv[start][k] == 'e')
                    interp = true;
                else if (argv[start][k] == 'E')
                    interp = false;
            }
            start++;
        }
        for (int a = start; a < argc; a++)
        {
            if (a > start)
                putchar(' ');
            if (!interp)
            {
                fputs(argv[a], stdout);
            }
            else
            {
                for (const char *s = argv[a]; *s; s++)
                {
                    if (*s == '\\' && s[1])
                    {
                        s++;
                        if (*s == 'n')
                            putchar('\n');
                        else if (*s == 't')
                            putchar('\t');
                        else if (*s == 'r')
                            putchar('\r');
                        else if (*s == '\\')
                            putchar('\\');
                        else if (*s == 'c')
                        {
                            no_nl = true;
                            a = argc;
                            break;
                        }
                        else
                        {
                            putchar('\\');
                            putchar(*s);
                        }
                    }
                    else
                        putchar(*s);
                }
            }
        }
        if (!no_nl)
            putchar('\n');
        free(arg_buf);
        free(argv);
        *out_exit_code = 0;
        return true;
    }
    if (has_prefix(input, "export ") || strcmp(input, "export") == 0 ||
        has_prefix(input, "set ") || strcmp(input, "set") == 0)
    {
        bool is_export = has_prefix(input, "export");
        int prefix_len = is_export ? 6 : 3;
        if (input[prefix_len] == '\0')
        {
            for (char **e = environ; e && *e; e++)
                printf("%s%s\n", is_export ? "export " : "", *e);
            *out_exit_code = 0;
            return true;
        }
        char *arg = input + prefix_len + 1;
        while (*arg == ' ')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const export_usage[] = {"export [NAME=VALUE ...]"};
            static const char *const set_usage[] = {"set [-e | +e | NAME=VALUE]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            struct cmd_help_spec spec = {
                is_export ? "export" : "set",
                is_export ? export_usage : set_usage,
                1,
                opts,
                CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(128 * sizeof(char *));
        int assign_rc = 0;
        if (abuf && av)
        {
            int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, 128);
            for (int k = 0; k < ac; k++)
            {
                if (!is_export && strcmp(av[k], "-e") == 0)
                    shell_errexit__ = true;
                else if (!is_export && strcmp(av[k], "+e") == 0)
                    shell_errexit__ = false;
                else if (!is_export && (av[k][0] == '-' || av[k][0] == '+') && strchr(av[k], '=') == NULL)
                    continue;
                else if (strchr(av[k], '='))
                {
                    if (!builtin__set_env_assign(av[k]))
                        assign_rc = 1;
                }
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = assign_rc;
        return true;
    }
    if (strcmp(input, "env") == 0)
    {
        for (char **e = environ; e && *e; e++)
            printf("%s\n", *e);
        *out_exit_code = 0;
        return true;
    }
    if (has_prefix(input, "unset ") || strcmp(input, "unset") == 0)
    {
        char *arg = (strcmp(input, "unset") == 0) ? (char *)"-h" : input + 6;
        while (*arg == ' ')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"unset <NAME...>"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"unset", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(128 * sizeof(char *));
        if (abuf && av)
        {
            int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, 128);
            for (int k = 0; k < ac; k++)
            {
                if (av[k][0] == '-')
                    continue;
                unsetenv(av[k]);
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "umask") == 0 || has_prefix(input, "umask "))
    {
        char *arg = (strcmp(input, "umask") == 0) ? (char *)"" : input + 5;
        while (*arg == ' ')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"umask [-p | -S] [mode]"};
            static const struct cmd_opt_doc opts[] = {
                {"-p", "display mask as reusable command"},
                {"-S", "display mask symbolically"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"umask", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (*arg == '\0' || strcmp(arg, "-p") == 0)
        {
            mode_t cur = umask(0);
            umask(cur);
            printf(strcmp(arg, "-p") == 0 ? "umask %04o\n" : "%04o\n", (u32)cur);
            cmd__tty_gap();
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-S") == 0)
        {
            mode_t cur = umask(0);
            umask(cur);
            u32 allowed = (~cur) & 0777U;
            printf("u=%s%s%s,g=%s%s%s,o=%s%s%s\n",
                   (allowed & 0400) ? "r" : "",
                   (allowed & 0200) ? "w" : "",
                   (allowed & 0100) ? "x" : "",
                   (allowed & 0040) ? "r" : "",
                   (allowed & 0020) ? "w" : "",
                   (allowed & 0010) ? "x" : "",
                   (allowed & 0004) ? "r" : "",
                   (allowed & 0002) ? "w" : "",
                   (allowed & 0001) ? "x" : "");
            cmd__tty_gap();
            *out_exit_code = 0;
            return true;
        }
        char *end = NULL;
        long val = strtol(arg, &end, 8);
        if (!*arg || (end && *end != '\0') || val < 0 || val > 0777)
        {
            fprintf(stderr, "umask: invalid mode '%s'.\n\n", arg);
            *out_exit_code = 1;
            return true;
        }
        umask((mode_t)val);
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "jobs") == 0 || has_prefix(input, "jobs "))
    {
        if ((cmd__allow_slash_flags() && strstr(input, "/?")) || strstr(input, "-h") ||
            strstr(input, "--help"))
        {
            static const char *const usage[] = {"jobs"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"jobs", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        jobs__list();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "wait") == 0 || has_prefix(input, "wait "))
    {
        if ((cmd__allow_slash_flags() && strstr(input, "/?")) || strstr(input, "-h") ||
            strstr(input, "--help"))
        {
            static const char *const usage[] = {"wait [%job | pid]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"wait", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        int jid = 0;
        if (has_prefix(input, "wait "))
        {
            char *p = input + 5;
            while (*p == ' ')
                p++;
            jid = (*p == '%') ? atoi(p + 1) : atoi(p);
        }
        *out_exit_code = jobs__wait(jid);
        return true;
    }
    if (strcmp(input, "fg") == 0 || has_prefix(input, "fg ") ||
        strcmp(input, "bg") == 0 || has_prefix(input, "bg "))
    {
        bool is_bg = (input[0] == 'b');
        const char *name = is_bg ? "bg" : "fg";
        if ((cmd__allow_slash_flags() && strstr(input, "/?")) || strstr(input, "-h") ||
            strstr(input, "--help"))
        {
            const char *usage_s = is_bg ? "bg [%job | pid]" : "fg [%job | pid]";
            const char *const usage[] = {usage_s};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            struct cmd_help_spec spec = {name, usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        int jid = 0;
        if (input[2] == ' ')
        {
            char *p = input + 3;
            while (*p == ' ')
                p++;
            jid = (*p == '%') ? atoi(p + 1) : atoi(p);
        }
        *out_exit_code = is_bg ? jobs__bg(jid) : jobs__fg(jid);
        return true;
    }
    if (has_prefix(input, "kill ") && strchr(input, '%'))
    {
        char *p = input + 5;
        while (*p == ' ')
            p++;
        int sig = 15;
        if (*p == '-')
        {
            p++;
            sig = atoi(p);
            while (*p && *p != ' ')
                p++;
            while (*p == ' ')
                p++;
        }
        int pid = jobs__resolve_pid(p);
        if (pid <= 0)
        {
            fprintf(stderr, "kill: %s: no such job.\n\n", p);
            *out_exit_code = 1;
            return true;
        }
        int ret = kill(pid, sig);
        if (ret == 0)
        {
            printf("kill: signal %d sent to process %d\n\n", sig, pid);
            *out_exit_code = 0;
        }
        else
        {
            fprintf(stderr, "kill: failed signal %d for process %d.\n\n", sig, pid);
            *out_exit_code = 1;
        }
        return true;
    }
    if (strcmp(input, "history") == 0 || has_prefix(input, "history "))
    {
        char *arg = (strcmp(input, "history") == 0) ? (char *)"" : input + 8;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"history [options]"};
            static const struct cmd_opt_doc opts[] = {
                {"-c, /c", "clear saved command history"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"history", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-c") == 0 || cmd__match_slash_ci(arg, "c"))
        {
            hist__clear();
            *out_exit_code = 0;
            return true;
        }
        int start = (shell_history_cnt__ > HISTORY_MAX) ? (shell_history_cnt__ - HISTORY_MAX) : 0;
        for (int i = start; i < shell_history_cnt__; i++)
            printf("  %4d  %s\n", i + 1, hist__fetch(i));
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "alias") == 0 || has_prefix(input, "alias "))
    {
        char *arg = (strcmp(input, "alias") == 0) ? (char *)"" : input + 6;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"alias [name | name=value]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"alias", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (*arg == '\0')
        {
            for (int i = 0; i < alias_cnt__; i++)
                printf("alias %s='%s'\n", alias_table__[i].name_, alias_table__[i].val_);
            if (alias_cnt__ > 0)
                cmd__tty_gap();
            *out_exit_code = 0;
            return true;
        }
        char *eq = strchr(arg, '=');
        if (!eq)
        {
            const char *v = alias__lookup(arg);
            if (!v)
            {
                fprintf(stderr, "alias: '%s': not found\n\n", arg);
                *out_exit_code = 1;
                return true;
            }
            printf("alias %s='%s'\n", arg, v);
            cmd__tty_gap();
            *out_exit_code = 0;
            return true;
        }
        *eq = '\0';
        char *val = eq + 1;
        int vlen = (int)strlen(val);
        if (vlen >= 2 && ((val[0] == '\'' && val[vlen - 1] == '\'') || (val[0] == '"' && val[vlen - 1] == '"')))
        {
            val[vlen - 1] = '\0';
            val++;
        }
        if (!alias__set(arg, val))
        {
            fprintf(stderr, "alias: cannot set '%s'\n\n", arg);
            *out_exit_code = 1;
            return true;
        }
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "unalias") == 0 || has_prefix(input, "unalias "))
    {
        char *arg = (strcmp(input, "unalias") == 0) ? (char *)"-h" : input + 8;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"unalias <name | -a>"};
            static const struct cmd_opt_doc opts[] = {
                {"-a, /a", "remove all alias definitions"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"unalias", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-a") == 0 || cmd__match_slash_ci(arg, "a"))
        {
            alias__unset_all();
            *out_exit_code = 0;
            return true;
        }
        if (!alias__unset(arg))
        {
            fprintf(stderr, "unalias: '%s': not found\n\n", arg);
            *out_exit_code = 1;
            return true;
        }
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "dirs") == 0 || has_prefix(input, "dirs "))
    {
        char *arg = (strcmp(input, "dirs") == 0) ? (char *)"" : input + 5;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"dirs [-c]"};
            static const struct cmd_opt_doc opts[] = {
                {"-c, /c", "clear the directory stack"},
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"dirs", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (strcmp(arg, "-c") == 0 || cmd__match_slash_ci(arg, "c"))
        {
            dir_stack_cnt__ = 0;
            *out_exit_code = 0;
            return true;
        }
        char cwd[256];
        printf("%s", cmd__fmt_cwd(cwd, sizeof(cwd)) ? cwd : ".");
        for (int i = dir_stack_cnt__ - 1; i >= 0; i--)
            printf(" %s", dir_stack__[i]);
        printf("\n");
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "pushd") == 0 || has_prefix(input, "pushd "))
    {
        char *arg = (strcmp(input, "pushd") == 0) ? (char *)"" : input + 6;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"pushd [dir]"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"pushd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        char cur[256];
        if (!cmd__fmt_cwd(cur, sizeof(cur)))
            strcpy(cur, ".");
        if (*arg == '\0')
        {
            if (dir_stack_cnt__ == 0)
            {
                fprintf(stderr, "pushd: no other directory\n\n");
                *out_exit_code = 1;
                return true;
            }
            char top[256];
            snprintf(top, sizeof(top), "%s", dir_stack__[dir_stack_cnt__ - 1]);
            if (builtin__chdir(top) != 0)
            {
                *out_exit_code = 1;
                return true;
            }
            snprintf(dir_stack__[dir_stack_cnt__ - 1], sizeof(dir_stack__[0]), "%s", cur);
        }
        else
        {
            if (dir_stack_cnt__ >= DIR_STACK_MAX)
            {
                fprintf(stderr, "pushd: directory stack full\n\n");
                *out_exit_code = 1;
                return true;
            }
            if (arg[0] == '"' || arg[0] == '\'')
            {
                char q = arg[0];
                int al = (int)strlen(arg);
                if (al >= 2 && arg[al - 1] == q)
                {
                    arg[al - 1] = '\0';
                    arg++;
                }
            }
            if (builtin__chdir(arg) != 0)
            {
                *out_exit_code = 1;
                return true;
            }
            snprintf(dir_stack__[dir_stack_cnt__++], sizeof(dir_stack__[0]), "%s", cur);
        }
        char now[256];
        printf("%s", cmd__fmt_cwd(now, sizeof(now)) ? now : ".");
        for (int i = dir_stack_cnt__ - 1; i >= 0; i--)
            printf(" %s", dir_stack__[i]);
        printf("\n");
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "popd") == 0 || has_prefix(input, "popd "))
    {
        char *arg = (strcmp(input, "popd") == 0) ? (char *)"" : input + 5;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"popd"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"popd", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        if (dir_stack_cnt__ == 0)
        {
            fprintf(stderr, "popd: directory stack empty\n\n");
            *out_exit_code = 1;
            return true;
        }
        const char *top = dir_stack__[dir_stack_cnt__ - 1];
        if (builtin__chdir(top) != 0)
        {
            *out_exit_code = 1;
            return true;
        }
        dir_stack_cnt__--;
        char now[256];
        printf("%s", cmd__fmt_cwd(now, sizeof(now)) ? now : ".");
        for (int i = dir_stack_cnt__ - 1; i >= 0; i--)
            printf(" %s", dir_stack__[i]);
        printf("\n");
        cmd__tty_gap();
        *out_exit_code = 0;
        return true;
    }
    if (strcmp(input, "source") == 0 || has_prefix(input, "source ") ||
        strcmp(input, ".") == 0 || has_prefix(input, ". ") ||
        strcmp(input, "call") == 0 || has_prefix(input, "call "))
    {
        int skip = has_prefix(input, "source") ? 6 : (has_prefix(input, "call") ? 4 : 1);
        char *arg = input + skip;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (*arg == '\0' || is_help_flag(arg))
        {
            static const char *const usage[] = {"source <script>", ". <script>", "call <script>"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"source", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = (*arg == '\0') ? 1 : 0;
            return true;
        }
        if ((arg[0] == '"' || arg[0] == '\'') && strlen(arg) >= 2)
        {
            char q = arg[0];
            int al = (int)strlen(arg);
            if (arg[al - 1] == q)
            {
                arg[al - 1] = '\0';
                arg++;
            }
        }
        *out_exit_code = shell__exec_script(arg);
        return true;
    }
    if (strcmp(input, "reload") == 0 || has_prefix(input, "reload "))
    {
        char *arg = (strcmp(input, "reload") == 0) ? (char *)"" : input + 7;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (is_help_flag(arg))
        {
            static const char *const usage[] = {"reload"};
            static const struct cmd_opt_doc opts[] = {
                {"-h, --help, /?", "display this help and exit"}};
            static const struct cmd_help_spec spec = {"reload", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            *out_exit_code = 0;
            return true;
        }
        shell__source_rc(true);
        *out_exit_code = 0;
        return true;
    }
    return false;
}

// end