// builtins.c
// last updated: 03/12/2026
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
#define SHELL_MAX_READONLY 64
static char shell_ro_vars__[SHELL_MAX_READONLY][64];
static int shell_ro_cnt__ = 0;
#define SHELL_MAX_TRAPS 32
static char *shell_traps__[SHELL_MAX_TRAPS];
static bool shell_trap_set__[SHELL_MAX_TRAPS];
static volatile sig_atomic_t shell_trap_pending__[SHELL_MAX_TRAPS];
static bool has_exit_trap_ran__ = false;
bool has_shell_cmdsub__ = false;
int shell_cmdsub_rc__ = 0;
static char **pos_owned_base__ = NULL;
static int pos_owned_cap__ = 0;
bool shell__is_readonly(const char *name)
{
    if (!name || !name[0])
        return false;
    for (int i = 0; i < shell_ro_cnt__; i++)
    {
        if (strcmp(shell_ro_vars__[i], name) == 0)
            return true;
    }
    return false;
}
static void shell__mark_readonly(const char *name)
{
    if (!name || !name[0] || shell__is_readonly(name))
        return;
    if (shell_ro_cnt__ < SHELL_MAX_READONLY)
        snprintf(shell_ro_vars__[shell_ro_cnt__++], sizeof(shell_ro_vars__[0]), "%s", name);
}
void shell__set_pos_args(int argc, char **argv)
{
    char **new_vec = NULL;
    if (argc > 0)
    {
        new_vec = (char **)malloc((usize)(argc + 1) * sizeof(char *));
        if (!new_vec)
            return;
        for (int i = 0; i < argc; i++)
            new_vec[i] = strdup(argv[i] ? argv[i] : "");
        new_vec[argc] = NULL;
    }
    if (pos_owned_base__)
    {
        for (int i = 0; i < pos_owned_cap__; i++)
            free(pos_owned_base__[i]);
        free(pos_owned_base__);
    }
    pos_owned_base__ = new_vec;
    pos_owned_cap__ = argc;
    shell_pos_argv__ = new_vec;
    shell_pos_argc__ = argc;
}
void shell__push_pos_args(struct shell_pos_frame *out_frame, int argc, char **argv)
{
    out_frame->saved_argv_ = shell_pos_argv__;
    out_frame->saved_argc_ = shell_pos_argc__;
    out_frame->saved_owned_base_ = pos_owned_base__;
    out_frame->saved_owned_cap_ = pos_owned_cap__;
    pos_owned_base__ = NULL;
    pos_owned_cap__ = 0;
    shell_pos_argv__ = (argc > 0) ? argv : NULL;
    shell_pos_argc__ = (argc > 0) ? argc : 0;
}
void shell__pop_pos_args(const struct shell_pos_frame *frame)
{
    if (pos_owned_base__)
    {
        for (int i = 0; i < pos_owned_cap__; i++)
            free(pos_owned_base__[i]);
        free(pos_owned_base__);
    }
    shell_pos_argv__ = frame->saved_argv_;
    shell_pos_argc__ = frame->saved_argc_;
    pos_owned_base__ = frame->saved_owned_base_;
    pos_owned_cap__ = frame->saved_owned_cap_;
}
static void trap__sig_handler(int sig)
{
    if (sig > 0 && sig < SHELL_MAX_TRAPS)
        shell_trap_pending__[sig] = 1;
}
static int trap__parse_sig(const char *s)
{
    if (!s || !s[0])
        return -1;
    if (cmd__ascii_eq_ci(s, "EXIT") || strcmp(s, "0") == 0)
        return 0;
    if (cmd__ascii_eq_ci(s, "HUP") || cmd__ascii_eq_ci(s, "SIGHUP") || strcmp(s, "1") == 0)
        return 1;
    if (cmd__ascii_eq_ci(s, "INT") || cmd__ascii_eq_ci(s, "SIGINT") || strcmp(s, "2") == 0)
        return 2;
    if (cmd__ascii_eq_ci(s, "QUIT") || cmd__ascii_eq_ci(s, "SIGQUIT") || strcmp(s, "3") == 0)
        return 3;
    if (cmd__ascii_eq_ci(s, "TERM") || cmd__ascii_eq_ci(s, "SIGTERM") || strcmp(s, "15") == 0)
        return 15;
    return -1;
}
static const char *trap__sig_name(int sig)
{
    switch (sig)
    {
    case 0:
        return "EXIT";
    case 1:
        return "HUP";
    case 2:
        return "INT";
    case 3:
        return "QUIT";
    case 15:
        return "TERM";
    default:
        return "?";
    }
}
void shell__poll_signal_traps(void)
{
    for (int sig = 1; sig < SHELL_MAX_TRAPS; sig++)
    {
        if (shell_trap_pending__[sig])
        {
            shell_trap_pending__[sig] = 0;
            if (shell_trap_set__[sig] && shell_traps__[sig] && shell_traps__[sig][0])
            {
                char *act = strdup(shell_traps__[sig]);
                if (act)
                {
                    shell__exec_posix_block(act);
                    free(act);
                }
            }
        }
    }
}
void shell__run_exit_trap(void)
{
    if (has_exit_trap_ran__)
        return;
    has_exit_trap_ran__ = true;
    if (!shell_trap_set__[0] || !shell_traps__[0] || shell_traps__[0][0] == '\0')
        return;
    bool prev_exit = has_shell_exit__;
    int prev_code = shell_exit_code__;
    has_shell_exit__ = false;
    char *act = strdup(shell_traps__[0]);
    if (act)
    {
        shell__exec_posix_block(act);
        free(act);
    }
    if (!has_shell_exit__)
    {
        has_shell_exit__ = prev_exit;
        shell_exit_code__ = prev_code;
    }
}
bool shell__is_builtin_name(const char *name)
{
    if (!name || !name[0])
        return false;
    static const char *const names[] = {
        ":", ".", "[", "alias", "bg", "break", "call", "cd", "chdir", "clear", "cls",
        "command", "continue", "dirs", "echo", "env", "eval", "exec", "exit", "export",
        "false", "fg", "history", "jobs", "local", "popd", "poweroff", "printf", "pushd",
        "quit", "read", "readonly", "reboot", "reload", "return", "set", "shift",
        "shutdown", "source", "test", "trap", "true", "type", "umask", "unalias",
        "unset", "wait"};
    for (usize i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    {
        if (strcmp(name, names[i]) == 0)
            return true;
    }
    return false;
}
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
    bool all_digits = true;
    for (int i = 0; name[i]; i++)
    {
        if (name[i] < '0' || name[i] > '9')
        {
            all_digits = false;
            break;
        }
    }
    if (all_digits)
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
        expand__append_int(out_buf, out_o, max_out, v ? (int)strlen(v) : 0);
        return;
    }
    int k = 0;
    if (expr[0] == '?' || expr[0] == '$' || expr[0] == '#' || expr[0] == '@' || expr[0] == '*')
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
    if (strcmp(varname, "?") == 0)
    {
        snprintf(num_tmp, sizeof(num_tmp), "%d", shell_last_exit__);
        val = num_tmp;
    }
    else if (strcmp(varname, "$") == 0)
    {
        snprintf(num_tmp, sizeof(num_tmp), "%d", shell_root_pid__ ? shell_root_pid__ : (int)getpid());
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
    if (!check_empty && (*op == '%' || *op == '#'))
    {
        if (!val)
            return;
        bool is_suffix = (*op == '%');
        bool is_longest = (op[1] == *op);
        const char *pat_raw = op + (is_longest ? 2 : 1);
        char pat[256];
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
                char raw[512];
                char exp_expr[512];
                int alen = aend - (i + 3);
                if (alen >= (int)sizeof(raw))
                    alen = (int)sizeof(raw) - 1;
                memcpy(raw, in + i + 3, (usize)alen);
                raw[alen] = '\0';
                shell__expand_word(raw, exp_expr, (int)sizeof(exp_expr));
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
            expand__append_val(out_buf, &o, max_out, expand__lookup_param(nm), is_in_double);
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
            expand__append_val(out_buf, &o, max_out, expand__lookup_var(varname, lnbuf), is_in_double);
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
                char raw[512];
                char exp_expr[512];
                int alen = aend - (i + 3);
                if (alen >= (int)sizeof(raw))
                    alen = (int)sizeof(raw) - 1;
                memcpy(raw, in + i + 3, (usize)alen);
                raw[alen] = '\0';
                shell__expand_heredoc(raw, exp_expr, (int)sizeof(exp_expr));
                expand__append_i64(out_buf, &o, max_out, shell__eval_arith(exp_expr));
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
                expand__brace_expr(expr, out_buf, &o, max_out, false);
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
            expand__append_str(out_buf, &o, max_out, expand__lookup_var(varname, lnbuf));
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
                char raw[512];
                char exp_expr[512];
                int alen = aend - (i + 3);
                if (alen >= (int)sizeof(raw))
                    alen = (int)sizeof(raw) - 1;
                memcpy(raw, in + i + 3, (usize)alen);
                raw[alen] = '\0';
                shell__expand_word(raw, exp_expr, (int)sizeof(exp_expr));
                expand__append_i64(out_buf, &o, max_out, shell__eval_arith(exp_expr));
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
                expand__brace_expr(expr, out_buf, &o, max_out, false);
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
            expand__append_str(out_buf, &o, max_out, expand__lookup_var(varname, lnbuf));
            i = end;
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
    if (shell__is_readonly(arg))
    {
        fprintf(stderr, "sh: %s: is read only\n", arg);
        return false;
    }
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
    if (strcmp(input, "test") == 0 || has_prefix(input, "test ") || has_prefix(input, "test\t") ||
        strcmp(input, "[") == 0 || has_prefix(input, "[ ") || has_prefix(input, "[\t") ||
        strcmp(input, "printf") == 0 || has_prefix(input, "printf ") || has_prefix(input, "printf\t"))
    {
        usize cap = strlen(input) + 16;
        char *abuf = (char *)malloc(cap);
        char **av = (char **)malloc(512 * sizeof(char *));
        if (!abuf || !av)
        {
            free(abuf);
            free(av);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(input, abuf, cap, av, 512);
        int rc = 1;
        bool was_handled = is_shell_posix_builtin_done(ac, av, &rc);
        free(abuf);
        free(av);
        if (was_handled)
        {
            *out_exit_code = rc;
            return true;
        }
    }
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
    if (has_prefix(input, "exec ") || has_prefix(input, "exec\t") || strcmp(input, "exec") == 0)
    {
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(512 * sizeof(char *));
        if (!abuf || !av)
        {
            free(abuf);
            free(av);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(input, abuf, SHELL_LINE_MAX, av, 512);
        *out_exit_code = (ac > 1) ? shell__exec_replace(ac - 1, av + 1) : 0;
        free(abuf);
        free(av);
        return true;
    }
    if (has_prefix(input, "eval ") || has_prefix(input, "eval\t") || strcmp(input, "eval") == 0)
    {
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(256 * sizeof(char *));
        char *joined = (char *)malloc(SHELL_LINE_MAX);
        if (!abuf || !av || !joined)
        {
            free(abuf);
            free(av);
            free(joined);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(input, abuf, SHELL_LINE_MAX, av, 256);
        int pos = 0;
        for (int i = 1; i < ac; i++)
        {
            if (i > 1 && pos < SHELL_LINE_MAX - 1)
                joined[pos++] = ' ';
            int l = (int)strlen(av[i]);
            if (pos + l >= SHELL_LINE_MAX)
                l = SHELL_LINE_MAX - 1 - pos;
            if (l > 0)
            {
                memcpy(joined + pos, av[i], (usize)l);
                pos += l;
            }
        }
        joined[pos] = '\0';
        *out_exit_code = (pos > 0) ? shell__exec_posix_block(joined) : 0;
        free(abuf);
        free(av);
        free(joined);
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
        char **av = (char **)malloc(256 * sizeof(char *));
        int assign_rc = 0;
        if (abuf && av)
        {
            int ac = is_export ? shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, 256)
                               : shell__split_ifs(arg, abuf, SHELL_LINE_MAX, av, 256);
            for (int k = 0; k < ac; k++)
            {
                if (!is_export && strcmp(av[k], "--") == 0)
                {
                    shell__set_pos_args(ac - (k + 1), av + k + 1);
                    break;
                }
                if (!is_export && (strcmp(av[k], "-o") == 0 || strcmp(av[k], "+o") == 0) && k + 1 < ac)
                {
                    bool on = (av[k][0] == '-');
                    const char *opt = av[++k];
                    if (strcmp(opt, "errexit") == 0)
                        shell_errexit__ = on;
                    continue;
                }
                if (!is_export && strcmp(av[k], "-e") == 0)
                    shell_errexit__ = true;
                else if (!is_export && strcmp(av[k], "+e") == 0)
                    shell_errexit__ = false;
                else if (!is_export && (av[k][0] == '-' || av[k][0] == '+') && strchr(av[k], '=') == NULL)
                    continue;
                else if ((is_export || !shell_posix_mode__) && is_ident_start(av[k][0]) && strchr(av[k], '=') != NULL)
                {
                    if (!builtin__set_env_assign(av[k]))
                        assign_rc = 1;
                }
                else if (!is_export)
                {
                    shell__set_pos_args(ac - k, av + k);
                    break;
                }
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = assign_rc;
        return true;
    }
    if (strcmp(input, "readonly") == 0 || has_prefix(input, "readonly "))
    {
        char *arg = (strcmp(input, "readonly") == 0) ? (char *)"" : input + 9;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (*arg == '\0' || strcmp(arg, "-p") == 0)
        {
            for (int i = 0; i < shell_ro_cnt__; i++)
            {
                const char *v = getenv(shell_ro_vars__[i]);
                if (v)
                    printf("readonly %s='%s'\n", shell_ro_vars__[i], v);
                else
                    printf("readonly %s\n", shell_ro_vars__[i]);
            }
            *out_exit_code = 0;
            return true;
        }
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(128 * sizeof(char *));
        int ro_rc = 0;
        if (abuf && av)
        {
            int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, 128);
            for (int k = 0; k < ac; k++)
            {
                if (strcmp(av[k], "--") == 0 || strcmp(av[k], "-p") == 0)
                    continue;
                char *eq = strchr(av[k], '=');
                if (eq)
                {
                    char vname[64];
                    usize nlen = (usize)(eq - av[k]);
                    if (nlen >= sizeof(vname))
                        nlen = sizeof(vname) - 1;
                    memcpy(vname, av[k], nlen);
                    vname[nlen] = '\0';
                    if (!builtin__set_env_assign(av[k]))
                        ro_rc = 1;
                    else
                        shell__mark_readonly(vname);
                }
                else
                    shell__mark_readonly(av[k]);
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = ro_rc;
        return true;
    }
    if (strcmp(input, "trap") == 0 || has_prefix(input, "trap "))
    {
        char *arg = (strcmp(input, "trap") == 0) ? (char *)"" : input + 5;
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (*arg == '\0')
        {
            for (int s = 0; s < SHELL_MAX_TRAPS; s++)
            {
                if (shell_trap_set__[s])
                    printf("trap -- '%s' %s\n", shell_traps__[s] ? shell_traps__[s] : "", trap__sig_name(s));
            }
            *out_exit_code = 0;
            return true;
        }
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(64 * sizeof(char *));
        int trap_rc = 0;
        if (abuf && av)
        {
            int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, 64);
            int idx = 0;
            if (idx < ac && strcmp(av[idx], "--") == 0)
                idx++;
            if (idx >= ac)
            {
                free(abuf);
                free(av);
                *out_exit_code = 0;
                return true;
            }
            bool is_reset = (strcmp(av[idx], "-") == 0);
            const char *action = is_reset ? NULL : av[idx];
            int sig_start = idx + 1;
            if (sig_start >= ac && trap__parse_sig(av[idx]) >= 0)
            {
                is_reset = true;
                action = NULL;
                sig_start = idx;
            }
            for (int k = sig_start; k < ac; k++)
            {
                int sig = trap__parse_sig(av[k]);
                if (sig < 0)
                {
                    trap_rc = 1;
                    continue;
                }
                if (is_reset)
                {
                    shell_trap_set__[sig] = false;
                    free(shell_traps__[sig]);
                    shell_traps__[sig] = NULL;
                    if (sig > 0)
                        signal(sig, SIG_DFL);
                }
                else
                {
                    shell_trap_set__[sig] = true;
                    free(shell_traps__[sig]);
                    shell_traps__[sig] = strdup(action ? action : "");
                    if (sig > 0)
                        signal(sig, (action && action[0] == '\0') ? SIG_IGN : trap__sig_handler);
                }
            }
        }
        free(abuf);
        free(av);
        *out_exit_code = trap_rc;
        return true;
    }
    if (strcmp(input, "read") == 0 || has_prefix(input, "read "))
    {
        char *arg = (strcmp(input, "read") == 0) ? (char *)"" : input + 5;
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(64 * sizeof(char *));
        char *line = (char *)malloc(SHELL_LINE_MAX);
        if (!abuf || !av || !line)
        {
            free(abuf);
            free(av);
            free(line);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, 64);
        bool raw_mode = false;
        const char *prompt = NULL;
        int var_start = 0;
        while (var_start < ac && av[var_start][0] == '-' && av[var_start][1] != '\0')
        {
            if (strcmp(av[var_start], "--") == 0)
            {
                var_start++;
                break;
            }
            if (strcmp(av[var_start], "-r") == 0)
                raw_mode = true;
            else if (strcmp(av[var_start], "-p") == 0 && var_start + 1 < ac)
                prompt = av[++var_start];
            var_start++;
        }
        if (prompt && isatty(0))
        {
            fputs(prompt, stderr);
            fflush(stderr);
        }
        int lpos = 0;
        bool got_any = false;
        for (;;)
        {
            char ch = 0;
            int n = read(0, &ch, 1);
            if (n <= 0)
                break;
            got_any = true;
            if (ch == '\r')
                continue;
            if (ch == '\n')
                break;
            if (!raw_mode && ch == '\\')
            {
                char nx = 0;
                int n2 = read(0, &nx, 1);
                if (n2 <= 0)
                    break;
                if (nx == '\n')
                    continue;
                if (lpos < SHELL_LINE_MAX - 1)
                    line[lpos++] = nx;
                continue;
            }
            if (lpos < SHELL_LINE_MAX - 1)
                line[lpos++] = ch;
        }
        line[lpos] = '\0';
        const char *ifs = getenv("IFS");
        if (!ifs)
            ifs = " \t\n";
        int nvars = ac - var_start;
        char *def_vars[1] = {(char *)"REPLY"};
        char **vars = (nvars > 0) ? (av + var_start) : def_vars;
        if (nvars <= 0)
            nvars = 1;
        char *p = line;
        for (int vi = 0; vi < nvars; vi++)
        {
            while (*p && (*p == ' ' || *p == '\t') && strchr(ifs, *p) != NULL)
                p++;
            if (vi == nvars - 1)
            {
                int elen = (int)strlen(p);
                while (elen > 0 && (p[elen - 1] == ' ' || p[elen - 1] == '\t') && strchr(ifs, p[elen - 1]) != NULL)
                    p[--elen] = '\0';
                if (!shell__is_readonly(vars[vi]))
                    setenv(vars[vi], p, 1);
                break;
            }
            char *start = p;
            while (*p && strchr(ifs, *p) == NULL)
                p++;
            char saved = *p;
            *p = '\0';
            if (!shell__is_readonly(vars[vi]))
                setenv(vars[vi], start, 1);
            if (saved)
                p++;
        }
        free(abuf);
        free(av);
        free(line);
        *out_exit_code = got_any ? 0 : 1;
        return true;
    }
    if (has_prefix(input, "command ") || has_prefix(input, "type "))
    {
        bool is_type = has_prefix(input, "type ");
        char *arg = input + (is_type ? 5 : 8);
        char *abuf = (char *)malloc(SHELL_LINE_MAX);
        char **av = (char **)malloc(128 * sizeof(char *));
        if (!abuf || !av)
        {
            free(abuf);
            free(av);
            *out_exit_code = 1;
            return true;
        }
        int ac = shell__split_argv(arg, abuf, SHELL_LINE_MAX, av, 128);
        bool opt_v = is_type;
        bool opt_V = is_type;
        int idx = 0;
        if (!is_type)
        {
            while (idx < ac && av[idx][0] == '-' && av[idx][1] != '\0')
            {
                if (strcmp(av[idx], "--") == 0)
                {
                    idx++;
                    break;
                }
                for (int c = 1; av[idx][c]; c++)
                {
                    if (av[idx][c] == 'v')
                        opt_v = true;
                    else if (av[idx][c] == 'V')
                        opt_V = true;
                }
                idx++;
            }
        }
        if (idx >= ac)
        {
            free(abuf);
            free(av);
            *out_exit_code = 0;
            return true;
        }
        if (opt_v || opt_V)
        {
            int rc = 0;
            for (int k = idx; k < ac; k++)
            {
                const char *nm = av[k];
                char resolved[256];
                if (shell__is_builtin_name(nm))
                {
                    if (opt_V)
                        printf("%s is a shell builtin\n", nm);
                    else
                        printf("%s\n", nm);
                }
                else if (shell__is_func_defined(nm))
                {
                    if (opt_V)
                        printf("%s is a shell function\n", nm);
                    else
                        printf("%s\n", nm);
                }
                else if (shell__resolve_exec_path(nm, resolved, sizeof(resolved)))
                {
                    if (opt_V)
                        printf("%s is %s\n", nm, resolved);
                    else
                        printf("%s\n", resolved);
                }
                else
                {
                    if (opt_V)
                        fprintf(stderr, "%s: not found\n", nm);
                    rc = 127;
                }
            }
            free(abuf);
            free(av);
            *out_exit_code = rc;
            return true;
        }
        int brc = 0;
        if (is_shell_posix_builtin_done(ac - idx, av + idx, &brc))
        {
            free(abuf);
            free(av);
            *out_exit_code = brc;
            return true;
        }
        char *sub = (char *)malloc(SHELL_LINE_MAX);
        if (sub)
        {
            usize sp = 0;
            sub[0] = '\0';
            for (int k = idx; k < ac; k++)
            {
                if (k > idx && sp + 1 < SHELL_LINE_MAX)
                    sub[sp++] = ' ';
                usize al = strlen(av[k]);
                if (sp + al + 1 < SHELL_LINE_MAX)
                {
                    memcpy(sub + sp, av[k], al);
                    sp += al;
                }
            }
            sub[sp] = '\0';
            int brc = 0;
            if (shell__is_builtin_name(av[idx]) && shell__try_builtin(sub, &brc))
                *out_exit_code = brc;
            else
                *out_exit_code = shell__exec_external(sub, false);
            free(sub);
        }
        else
            *out_exit_code = 1;
        free(abuf);
        free(av);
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
            static const struct cmd_opt_doc opts[] = {{"-h, --help, /?", "display this help and exit"}};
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