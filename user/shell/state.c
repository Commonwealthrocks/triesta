// state.c
// last updated: 07/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
#define SHELL_MAX_READONLY 128
#define SHELL_MAX_TRAPS 32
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
        fprintf(stderr, "shell: invalid path_divisor '%s' (expected slash, backslash or hybrid)\n", val ? val : "");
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
static char shell_ro_vars__[SHELL_MAX_READONLY][64];
static int shell_ro_cnt__ = 0;
static char *shell_traps__[SHELL_MAX_TRAPS];
static bool is_trap_set__[SHELL_MAX_TRAPS];
static volatile sig_atomic_t shell_trap_pending__[SHELL_MAX_TRAPS];
static bool has_exit_trap_ran__ = false;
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
void shell__mark_readonly(const char *name)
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
int shell__parse_trap_sig(const char *s)
{
    if (!s || !s[0])
        return -1;
    if (cmd__ascii_eq_ci(s, "EXIT") || strcmp(s, "0") == 0)
        return 0;
    const char *p = s;
    if (cmd__ascii_eq_ci(p, "SIG") == false &&
        (p[0] == 'S' || p[0] == 's') &&
        (p[1] == 'I' || p[1] == 'i') &&
        (p[2] == 'G' || p[2] == 'g'))
        p += 3;
    static const struct
    {
        const char *name_;
        int num_;
    } sigs[] = {
        {"HUP", 1}, {"INT", 2}, {"QUIT", 3}, {"ILL", 4}, {"TRAP", 5},
        {"ABRT", 6}, {"BUS", 7}, {"FPE", 8}, {"KILL", 9}, {"USR1", 10},
        {"SEGV", 11}, {"USR2", 12}, {"PIPE", 13}, {"ALRM", 14}, {"TERM", 15},
        {"CHLD", 17}, {"CONT", 18}, {"STOP", 19}, {"TSTP", 20}, {"TTIN", 21},
        {"TTOU", 22}, {"WINCH", 28}};
    for (usize i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
    {
        if (cmd__ascii_eq_ci(p, sigs[i].name_))
            return sigs[i].num_;
    }
    if (s[0] >= '0' && s[0] <= '9')
    {
        char *end = NULL;
        long n = strtol(s, &end, 10);
        if (end && *end == '\0' && n >= 0 && n < 32)
            return (int)n;
    }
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
            if (is_trap_set__[sig] && shell_traps__[sig] && shell_traps__[sig][0])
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
    if (!is_trap_set__[0] || !shell_traps__[0] || shell_traps__[0][0] == '\0')
        return;
    bool was_exiting = has_shell_exit__;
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
        has_shell_exit__ = was_exiting;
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
        "false", "fg", "getopts", "history", "jobs", "local", "popd", "poweroff", "printf",
        "pushd", "quit", "read", "readonly", "reboot", "reload", "return", "set", "shift",
        "shutdown", "source", "test", "trap", "true", "type", "ulimit", "umask", "unalias",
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
static bool is_valid_alias_name(const char *s)
{
    if (!s || !s[0])
        return false;
    for (int i = 0; s[i]; i++)
    {
        u8 c = (u8)s[i];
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
void shell__source_rc(bool is_include_user)
{
    rc__try_source("/System/Configuration/shellrc");
    if (!is_include_user)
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
void shell__print_readonly(void)
{
    for (int i = 0; i < shell_ro_cnt__; i++)
    {
        const char *v = getenv(shell_ro_vars__[i]);
        if (v)
            printf("readonly %s='%s'\n", shell_ro_vars__[i], v);
        else
            printf("readonly %s\n", shell_ro_vars__[i]);
    }
}
void shell__print_traps(void)
{
    for (int s = 0; s < SHELL_MAX_TRAPS; s++)
    {
        if (is_trap_set__[s])
            printf("trap -- '%s' %s\n", shell_traps__[s] ? shell_traps__[s] : "", trap__sig_name(s));
    }
}
void shell__set_trap(int sig, const char *action, bool is_clear)
{
    if (sig < 0 || sig >= SHELL_MAX_TRAPS)
        return;
    if (is_clear)
    {
        is_trap_set__[sig] = false;
        free(shell_traps__[sig]);
        shell_traps__[sig] = NULL;
        if (sig > 0)
            signal(sig, SIG_DFL);
    }
    else
    {
        is_trap_set__[sig] = true;
        free(shell_traps__[sig]);
        shell_traps__[sig] = strdup(action ? action : "");
        if (sig > 0)
            signal(sig, (action && action[0] == '\0') ? SIG_IGN : trap__sig_handler);
    }
}

// end