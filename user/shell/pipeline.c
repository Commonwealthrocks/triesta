// pipeline.c
// last updated: 29/11/2026
#include "shell.h"
#include <errno.h>
#include <sys/wait.h>
static char *pipe__find_str_unquoted(char *str, const char *sub)
{
    char quote = 0;
    int paren_depth = 0;
    usize sub_len = strlen(sub);
    while (*str)
    {
        if (*str == '\\' &&
            ((quote == 0 && is_shell_escape_char(str[1])) ||
             (quote == '"' && (str[1] == '"' || str[1] == '\\'))))
        {
            str += 2;
            continue;
        }
        if (*str == '"' || *str == '\'')
        {
            if (quote == 0)
                quote = *str;
            else if (quote == *str)
                quote = 0;
        }
        else if (!quote)
        {
            if (*str == '(')
                paren_depth++;
            else if (*str == ')' && paren_depth > 0)
                paren_depth--;
            else if (paren_depth == 0 && strncmp(str, sub, sub_len) == 0)
                return str;
        }
        str++;
    }
    return NULL;
}
static char *pipe__find_chain_op(char *str, int *out_op)
{
    char *start = str;
    char quote = 0;
    int paren_depth = 0;
    while (*str)
    {
        if (*str == '\\' &&
            ((quote == 0 && is_shell_escape_char(str[1])) ||
             (quote == '"' && (str[1] == '"' || str[1] == '\\'))))
        {
            str += 2;
            continue;
        }
        if (*str == '"' || *str == '\'')
        {
            if (quote == 0)
                quote = *str;
            else if (quote == *str)
                quote = 0;
        }
        else if (!quote)
        {
            if (*str == '(')
            {
                paren_depth++;
            }
            else if (*str == ')' && paren_depth > 0)
            {
                paren_depth--;
            }
            else if (paren_depth == 0)
            {
                if (strncmp(str, "&&", 2) == 0)
                {
                    *out_op = 2;
                    return str;
                }
                if (strncmp(str, "||", 2) == 0)
                {
                    *out_op = 3;
                    return str;
                }
                if (*str == ';')
                {
                    *out_op = 1;
                    return str;
                }
                if (*str == '&')
                {
                    if ((str > start && str[-1] == '>') || str[1] == '>')
                    {
                        str++;
                        continue;
                    }
                    *out_op = 4;
                    return str;
                }
            }
        }
        str++;
    }
    return NULL;
}
static bool is_enclosing_subshell(const char *input, int len)
{
    if (len < 2 || input[0] != '(' || input[len - 1] != ')')
        return false;
    char quote = 0;
    int depth = 0;
    for (int i = 0; i < len; i++)
    {
        if (i + 1 < len && input[i] == '\\' &&
            ((quote == 0 && is_shell_escape_char(input[i + 1])) ||
             (quote == '"' &&
              (input[i + 1] == '"' || input[i + 1] == '\\'))))
        {
            i++;
            continue;
        }
        if (input[i] == '"' || input[i] == '\'')
        {
            if (quote == 0)
                quote = input[i];
            else if (quote == input[i])
                quote = 0;
        }
        else if (!quote)
        {
            if (input[i] == '(')
            {
                depth++;
            }
            else if (input[i] == ')')
            {
                depth--;
                if (depth == 0 && i < len - 1)
                    return false;
            }
        }
    }
    return depth == 0;
}
static void pipe__report_open_err(const char *file, const char *mode, int err)
{
    int e = (errno != 0) ? errno : ((err < 0) ? -err : err);
    fprintf(stderr, "shell: '%s' (%s): %s\n\n", file, mode, shell__win_err_msg(e, false));
}
static int pipe__save_fd(int target_fd)
{
    return fcntl(target_fd, F_DUPFD_CLOEXEC, 10);
}
static void pipe__restore_fd(int saved_fd, int target_fd)
{
    if (saved_fd >= 0)
    {
        dup2(saved_fd, target_fd);
        close(saved_fd);
    }
    else
    {
        dup2(-1, target_fd);
    }
}
static void pipe__strip_comment(char *s)
{
    char quote = 0;
    for (int i = 0; s[i]; i++)
    {
        if (s[i] == '\\' && quote != '\'' && s[i + 1])
        {
            i++;
            continue;
        }
        if (s[i] == '"' || s[i] == '\'')
        {
            if (quote == 0)
                quote = s[i];
            else if (quote == s[i])
                quote = 0;
        }
        else if (quote == 0 && s[i] == '#' &&
                 (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t'))
        {
            s[i] = '\0';
            break;
        }
    }
}
int shell__exec_cmd(char *input)
{
    int ctrl_rc = 0;
    if (shell__try_posix_ctrl(input, &ctrl_rc))
        return ctrl_rc;
    pipe__strip_comment(input);
    while (*input == ' ' || *input == '\t')
        input++;
    if (!*input)
        return 0;
    int op = 0;
    char *op_ptr = pipe__find_chain_op(input, &op);
    if (op_ptr)
    {
        *op_ptr = '\0';
        char *cmd1 = input;
        char *cmd2 = op_ptr + (op == 1 || op == 4 ? 1 : 2);
        while (*cmd2 == ' ')
            cmd2++;
        int ret = 0;
        if (op == 4)
        {
            while (*cmd1 == ' ')
                cmd1++;
            if (pipe__find_str_unquoted(cmd1, "|") ||
                pipe__find_str_unquoted(cmd1, ">") ||
                pipe__find_str_unquoted(cmd1, "<"))
            {
                int pid = fork();
                if (pid == 0)
                {
                    extern char **environ;
                    char *sh_argv[4] = {(char *)"sh", (char *)"-c", cmd1, NULL};
                    execve("/System/shell.elf", sh_argv, environ);
                    _exit(127);
                }
                if (pid > 0)
                {
                    jobs__add(pid, cmd1);
                    ret = 0;
                }
                else
                {
                    ret = 1;
                }
            }
            else
            {
                ret = shell__exec_one_ex(cmd1, true);
            }
            shell_last_exit__ = shell__normalize_exit(ret);
            if (*cmd2 && !has_shell_exit__ && shell_loop_ctrl__ == 0)
                ret = shell__exec_cmd(cmd2);
        }
        else
        {
            ret = shell__exec_cmd(cmd1);
            shell_last_exit__ = shell__normalize_exit(ret);
            if (has_shell_exit__ || shell_loop_ctrl__ != 0)
                return ret;
            if (op == 1 && *cmd2)
                ret = shell__exec_cmd(cmd2);
            else if (op == 2 && shell_last_exit__ == 0 && *cmd2)
                ret = shell__exec_cmd(cmd2);
            else if (op == 3 && shell_last_exit__ != 0 && *cmd2)
                ret = shell__exec_cmd(cmd2);
        }
        return ret;
    }
    char *pipe_ptr = pipe__find_str_unquoted(input, "|");
    if (pipe_ptr)
    {
        *pipe_ptr = '\0';
        char *cmd1 = input;
        char *cmd2 = pipe_ptr + 1;
        while (*cmd2 == ' ' || *cmd2 == '\t')
            cmd2++;
        int pipefd[2];
        if (pipe(pipefd) == 0)
        {
            int pid1 = fork();
            if (pid1 == 0)
            {
                close(pipefd[0]);
                dup2(pipefd[1], 1);
                close(pipefd[1]);
                int rc = shell__exec_cmd(cmd1);
                fflush(stdout);
                _exit(has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc));
            }
            close(pipefd[1]);
            int saved_stdin = pipe__save_fd(0);
            dup2(pipefd[0], 0);
            close(pipefd[0]);
            int err = shell__exec_cmd(cmd2);
            pipe__restore_fd(saved_stdin, 0);
            if (pid1 > 0)
            {
                int st = 0;
                waitpid(pid1, &st, 0);
            }
            return err;
        }
        return 1;
    }
    struct redir_op
    {
        const char *tok_;
        int len_;
        int kind_;
        int flags_;
        const char *mode_desc_;
    };
    static const struct redir_op ops__[] =
        {
            {"2>&1", 4, 4, 0, ""},
            {"1>&2", 4, 5, 0, ""},
            {"&>>", 3, 2, O_WRONLY | O_CREAT | O_APPEND,
             "append writing (stdout+stderr)"},
            {"&>", 2, 2, O_WRONLY | O_CREAT | O_TRUNC,
             "writing (stdout+stderr)"},
            {"2>>", 3, 1, O_WRONLY | O_CREAT | O_APPEND,
             "append writing (stderr)"},
            {"2>", 2, 1, O_WRONLY | O_CREAT | O_TRUNC,
             "writing (stderr)"},
            {">>", 2, 0, O_WRONLY | O_CREAT | O_APPEND, "append writing"},
            {">", 1, 0, O_WRONLY | O_CREAT | O_TRUNC, "writing"},
            {"<", 1, 3, O_RDONLY, "reading"}};
    char *best_ptr = NULL;
    const struct redir_op *best_op = NULL;
    for (int oi = 0; oi < (int)(sizeof(ops__) / sizeof(ops__[0])); oi++)
    {
        char *p = pipe__find_str_unquoted(input, ops__[oi].tok_);
        if (p && (!best_ptr || p < best_ptr))
        {
            best_ptr = p;
            best_op = &ops__[oi];
        }
    }
    if (best_ptr && best_op)
    {
        if (best_op->kind_ == 4 || best_op->kind_ == 5)
        {
            int src_fd = (best_op->kind_ == 4) ? 1 : 2;
            int dst_fd = (best_op->kind_ == 4) ? 2 : 1;
            for (int k = 0; k < best_op->len_; k++)
                best_ptr[k] = ' ';
            int saved = pipe__save_fd(dst_fd);
            dup2(src_fd, dst_fd);
            int err = shell__exec_cmd(input);
            pipe__restore_fd(saved, dst_fd);
            return err;
        }
        char *scan = best_ptr + best_op->len_;
        while (*scan == ' ' || *scan == '\t')
            scan++;
        char filename[256];
        int fn = 0;
        char q = 0;
        while (*scan)
        {
            if (q == 0)
            {
                if (*scan == '"' || *scan == '\'')
                {
                    q = *scan++;
                    continue;
                }
                if (*scan == '\\' && is_shell_escape_char(scan[1]))
                {
                    scan++;
                    if (fn < (int)sizeof(filename) - 1)
                        filename[fn++] = *scan;
                    scan++;
                    continue;
                }
                if (*scan == ' ' || *scan == '\t' || *scan == '<' ||
                    *scan == '>')
                    break;
            }
            else if (*scan == q)
            {
                q = 0;
                scan++;
                continue;
            }
            if (fn < (int)sizeof(filename) - 1)
                filename[fn++] = *scan;
            scan++;
        }
        filename[fn] = '\0';
        for (char *clr = best_ptr; clr < scan; clr++)
            *clr = ' ';
        if (fn == 0)
        {
            fprintf(stderr, "The syntax of the command is incorrect.\n\n");
            return -err_inval;
        }
        int fd = (best_op->kind_ == 3)
                     ? open(filename, best_op->flags_)
                     : open(filename, best_op->flags_, 0644);
        if (fd < 0)
        {
            pipe__report_open_err(filename, best_op->mode_desc_, fd);
            return -err_noent;
        }
        if (best_op->kind_ == 2)
        {
            int saved_out = pipe__save_fd(1);
            int saved_err = pipe__save_fd(2);
            dup2(fd, 1);
            dup2(fd, 2);
            if (fd > 2)
                close(fd);
            int err = shell__exec_cmd(input);
            pipe__restore_fd(saved_out, 1);
            pipe__restore_fd(saved_err, 2);
            return err;
        }
        int target_fd = (best_op->kind_ == 3) ? 0 : ((best_op->kind_ == 1) ? 2 : 1);
        int saved = pipe__save_fd(target_fd);
        dup2(fd, target_fd);
        if (fd > 2)
            close(fd);
        int err = shell__exec_cmd(input);
        pipe__restore_fd(saved, target_fd);
        return err;
    }
    int len = (int)strlen(input);
    while (len > 0 && (input[len - 1] == ' ' || input[len - 1] == '\t'))
        input[--len] = '\0';
    if (is_enclosing_subshell(input, len))
    {
        input[len - 1] = '\0';
        int pid = fork();
        if (pid == 0)
        {
            int rc = shell__exec_cmd(input + 1);
            fflush(stdout);
            _exit(has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc));
        }
        if (pid > 0)
        {
            int st = 0;
            waitpid(pid, &st, 0);
            if (WIFEXITED(st))
                return WEXITSTATUS(st);
            if (WIFSIGNALED(st))
                return 128 + WTERMSIG(st);
            return -err_io;
        }
        return -err_again;
    }
    return shell__exec_one(input);
}

// end