// shell.h
// last updated: 25/11/2026
#pragma once
#include <errno.h>
#include <fcntl.h>
#include "../cmds/cmd_common.h"
#define HISTORY_MAX 32
extern char shell_history__[HISTORY_MAX][1024];
extern int shell_history_cnt__;
extern int shell_last_exit__;
extern bool has_shell_exit__;
extern int shell_exit_code__;
bool has_prefix_ci(const char *str, const char *prefix);
bool has_prefix(const char *str, const char *prefix);
bool is_glob_match(const char *pat, const char *str);
bool is_entry_glob_match(const char *pat, const char *name);
void shell__expand_globs(const char *input, char *out_buf, int max_out);
void hist__add(const char *line);
const char *hist__fetch(int idx);
void ac__reset(void);
void ac__handle(char *buf, int *out_len, int *out_cursor, int max_len, bool is_reverse, const char *cwd_buf);
void shell__restore_termios(void);
void shell__probe_winsize(void);
void shell__redraw_line(char *buf, int len, int cursor, const char *cwd_buf);
void shell__readline(char *out_buf, int max_len, const char *cwd_buf);
void shell__expand_vars(const char *in, char *out_buf, int max_out);
bool shell__try_builtin(char *input, int *out_exit_code);
int shell__exec_one(char *input);
int shell__exec_one_ex(char *input, bool is_bg);
int shell__exec_script(const char *path);
int shell__exec_cmd(char *input);
#include "jobs.h"
// backslash escapes metacharacters so DOS-style paths still work
static inline bool is_shell_escape_char(char c)
{
    return c == '"' || c == '\'' || c == '\\' ||
           c == '|' || c == '&' || c == ';' || c == '<' || c == '>' ||
           c == '(' || c == ')' || c == '$' || c == '*' || c == '?';
}
static inline const char *shell__win_err_msg(int err, bool is_path)
{
    int e = (err < 0) ? -err : err;
    switch (e)
    {
    case ENOENT:
        return is_path ? "The system cannot find the path specified."
                       : "The system cannot find the file specified.";
    case ENOTDIR:
        return "The directory name is invalid.";
    case EACCES:
    case EPERM:
    case EISDIR:
        return "Access is denied.";
    case EEXIST:
        return "The file exists.";
    case ENOSPC:
        return "There is not enough space on the disk.";
    case EROFS:
        return "The media is write protected.";
    case ENAMETOOLONG:
        return "The filename or extension is too long.";
    default:
        return strerror(e);
    }
}

// end