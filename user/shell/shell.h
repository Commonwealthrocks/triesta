// shell.h
// last updated: 07/12/2026
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include "../cmds/cmd_common.h"
#define HISTORY_MAX 256
#define SHELL_MAX_ALIASES 64
#define SHELL_LINE_MAX 131072
#define SHELL_MAX_ARGS 4096
#define SHELL_VARNAME_MAX 512
#define SHELL_CTL_ESC '\x01'
#define SHELL_CTL_DELIM '\x02'
extern char shell_history__[HISTORY_MAX][1024];
extern int shell_history_cnt__;
extern int shell_last_exit__;
extern bool has_shell_exit__;
extern int shell_exit_code__;
extern bool shell_posix_mode__;
extern bool is_shell_interactive__;
extern bool shell_errexit__;
extern bool is_shell_nounset__;
extern bool is_shell_xtrace__;
extern bool is_shell_noglob__;
extern bool is_shell_pipefail__;
extern bool has_shell_nounset_err__;
void shell__fmt_opt_flags(char *out_buf, usize cap);
bool shell__set_opt_by_name(const char *name, bool is_on);
void shell__print_opts(bool is_reusable);
void shell__reset_getopts(void);
extern int shell_loop_ctrl__;
extern bool shell_func_returning__;
extern int shell_func_retcode__;
extern bool has_shell_cmdsub__;
extern int shell_cmdsub_rc__;
extern int shell_lineno__;
extern int shell_root_pid__;
extern enum cmd_path_divisor shell_path_div__;
extern enum cmd_path_display shell_path_disp__;
bool shell__set_path_divisor(const char *val);
bool shell__set_path_display(const char *val);
enum cmd_path_display shell__eff_path_display(void);
void shell__sync_path_policy_env(void);
bool shell__apply_policy_var(const char *name, const char *val, bool *out_handled);
void shell__fmt_prompt(char *out_buf, usize cap);
bool shell__try_call_func(const char *cmd, int argc, char **argv, int *out_rc);
bool has_shell_funcs(void);
bool shell__is_func_defined(const char *name);
bool shell__is_builtin_name(const char *name);
bool is_shell_posix_builtin_done(int argc, char **argv, int *out_rc);
bool shell__is_readonly(const char *name);
void shell__mark_readonly(const char *name);
void shell__print_readonly(void);
int shell__parse_trap_sig(const char *s);
void shell__print_traps(void);
void shell__set_trap(int sig, const char *action, bool is_clear);
bool shell__resolve_exec_path(const char *cmd, char *out_path, usize cap);
struct shell_pos_frame
{
    char **saved_argv_;
    int saved_argc_;
    char **saved_owned_base_;
    int saved_owned_cap_;
};
void shell__set_pos_args(int argc, char **argv);
void shell__push_pos_args(struct shell_pos_frame *out_frame, int argc, char **argv);
void shell__pop_pos_args(const struct shell_pos_frame *frame);
void shell__run_exit_trap(void);
void shell__poll_signal_traps(void);
int shell__exec_external(char *input, bool is_bg);
int shell__save_fd(int target_fd);
void shell__restore_fd(int saved_fd, int target_fd);
int shell__apply_tail_redirs(char *tail_str, int saved_fds[16], int target_fds[16], int *out_cnt, char **out_rest);
void shell__restore_tail_redirs(const int saved_fds[16], const int target_fds[16], int cnt);
bool is_shell_heredoc_expand_path(const char *path);
char *ctrl__rewrite_heredocs(const char *src, char (**out_hd_paths)[64], int *out_hd_cnt);
void shell__heredoc_cleanup(char (*hd_paths)[64], int hd_cnt);
bool ctrl__is_kw_delim(char c);
bool ctrl__is_kw_at(const char *s, int pos, const char *kw);
char *ctrl__dup_slice(const char *s, int start, int end);
int ctrl__find_kw(const char *s, int pos, const char *const *targets, int ntargets, int *out_which);
int ctrl__exec_if(const char *s);
int ctrl__exec_for(const char *s);
int ctrl__exec_while(const char *s, bool is_until);
int ctrl__exec_case(const char *s);
bool ctrl__is_func_hdr_prefix(const char *s, int len);
bool ctrl__parse_func_def(const char *s, char *out_name, usize name_cap, int *out_body_start, int *out_body_end);
void ctrl__store_func(const char *name, const char *body, int len);
extern const char *shell_arg0__;
extern char **shell_pos_argv__;
extern int shell_pos_argc__;
bool has_prefix_ci(const char *str, const char *prefix);
bool has_prefix(const char *str, const char *prefix);
bool is_glob_match(const char *pat, const char *str);
bool is_entry_glob_match(const char *pat, const char *name);
void shell__expand_globs(const char *input, char *out_buf, int max_out);
void hist__add(const char *line);
void hist__load(void);
void hist__save(void);
void hist__clear(void);
void hist__set_persist(bool enabled);
bool hist__extract_arg(const char *line, int which, char *out, int cap);
int hist__expand_line(const char *in, char *out, int cap, bool *out_did_expand);
const char *hist__fetch(int idx);
void ac__reset(void);
void ac__handle(char *buf, int *out_len, int *out_cursor, int max_len, bool is_reverse, const char *cwd_buf);
void shell__restore_termios(void);
void shell__probe_winsize(void);
int shell__has_cpr_terminal(void);
void shell__redraw_line(char *buf, int len, int cursor, const char *cwd_buf);
void shell__readline(char *out_buf, int max_len, const char *cwd_buf);
void shell__expand_vars(const char *in, char *out_buf, int max_out);
void shell__expand_cmdsub(const char *in, char *out_buf, int max_out);
void shell__expand_heredoc(const char *in, char *out_buf, int max_out);
void shell__expand_word(const char *in, char *out_buf, int max_out);
i64 shell__eval_arith(const char *expr);
int shell__split_argv(const char *input, char *out_storage, usize storage_sz, char **out_argv, int max_args);
int shell__split_ifs(const char *input, char *out_buf, usize cap, char **out_argv, int max_args);
int shell__normalize_exit(int rc);
char *shell__find_chain_op(char *str, int *out_op);
bool shell__try_posix_ctrl(char *input, int *out_rc);
int shell__exec_posix_block(const char *src);
void shell__sync_cwd(void);
void shell__source_rc(bool include_user);
bool alias__set(const char *name, const char *val);
bool alias__unset(const char *name);
void alias__unset_all(void);
const char *alias__lookup(const char *name);
int alias__count(void);
void alias__entry(int idx, const char **out_name, const char **out_val);
bool shell__try_builtin(char *input, int *out_exit_code);
int shell__exec_one(char *input);
int shell__exec_one_ex(char *input, bool is_bg);
int shell__exec_script(const char *path);
int shell__exec_cmd(char *input);
int shell__exec_cmd_single(char *input);
int shell__exec_replace(int argc, char **argv);
#include "jobs.h"
static inline bool is_shell_path_sep(char c)
{
    if (shell_posix_mode__ || shell_path_div__ == CMD_DIV_SLASH)
        return c == '/';
    if (shell_path_div__ == CMD_DIV_BACKSLASH)
        return c == '\\';
    return c == '/' || c == '\\';
}
static inline bool is_shell_escape_char(char c)
{
    if ((shell_posix_mode__ || shell_path_div__ == CMD_DIV_SLASH) && c != '\0')
        return true;
    return c == '"' || c == '\'' || c == '`' || c == '\\' || c == '|' || c == '&' || c == ';' || c == '<' || c == '>' || c == '(' || c == ')' || c == '$' || c == '*' || c == '?';
}
static inline const char *shell__win_err_msg(int err, bool is_path)
{
    int e = (err < 0) ? -err : err;
    switch (e)
    {
    case ENOENT:
        return is_path ? "the system cannot find the path specified" : "the system cannot find the file specified";
    case ENOTDIR:
        return "the directory name is invalid";
    case EACCES:
    case EPERM:
    case EISDIR:
        return "access is denied";
    case EEXIST:
        return "the file exists";
    case ENOSPC:
        return "there is not enough space on the disk";
    case EROFS:
        return "the media is write protected";
    case ENAMETOOLONG:
        return "the filename or extension is too long";
    default:
        return strerror(e);
    }
}

// end