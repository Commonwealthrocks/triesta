// pipeline.c
// last updated: 27/12/2026
#include "shell.h"
#include <errno.h>
#include <sys/wait.h>
static int pipe_skip_quoted_or_subst(const char *s, int i)
{
    char c = s[i];
    if (c == '\\' && s[i + 1])
        return i + 2;
    if (c == '\'')
    {
        i++;
        while (s[i] && s[i] != '\'')
            i++;
        return s[i] ? (i + 1) : i;
    }
    if (c == '"')
    {
        int e = shell__skip_double_quote(s, i);
        return s[e] ? (e + 1) : e;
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
        return s[i] ? (i + 1) : i;
    }
    if (c == '$' && s[i + 1] == '(' && s[i + 2] == '(')
    {
        int e = shell__find_arith_end(s, i + 3);
        if (e >= 0)
            return e + 2;
    }
    if (c == '$' && s[i + 1] == '(')
    {
        int e = shell__find_cmdsub_end(s, i + 2);
        if (e >= 0)
            return e + 1;
    }
    if (c == '$' && s[i + 1] == '{')
    {
        int e = shell__find_brace_end(s, i + 2);
        if (e >= 0)
            return e + 1;
    }
    return -1;
}
static char *pipe__find_pipe_unquoted(char *str)
{
    int paren_depth = 0;
    int brace_depth = 0;
    bool is_at_cmd = true;
    for (int i = 0; str[i];)
    {
        int nxt = pipe_skip_quoted_or_subst(str, i);
        if (nxt >= 0)
        {
            i = nxt;
            is_at_cmd = false;
            continue;
        }
        char c = str[i];
        if (c == '#' && (i == 0 || str[i - 1] == ' ' || str[i - 1] == '\t' || str[i - 1] == '\n' || str[i - 1] == ';'))
        {
            while (str[i] && str[i] != '\n')
                i++;
            if (str[i])
                i++;
            is_at_cmd = true;
            continue;
        }
        if (c == '[' && str[i + 1] == '[' && is_at_cmd && ctrl__is_kw_delim(str[i + 2]))
        {
            i += 2;
            while (str[i])
            {
                int qn = pipe_skip_quoted_or_subst(str, i);
                if (qn >= 0)
                {
                    i = qn;
                    continue;
                }
                if (str[i] == ']' && str[i + 1] == ']' && ctrl__is_kw_delim(str[i + 2]))
                {
                    i += 2;
                    break;
                }
                i++;
            }
            is_at_cmd = false;
            continue;
        }
        if (c == '(' && is_at_cmd)
        {
            paren_depth++;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (c == ')' && paren_depth > 0)
        {
            paren_depth--;
            is_at_cmd = false;
            i++;
            continue;
        }
        if (c == '{' && is_at_cmd && ctrl__is_kw_delim(str[i + 1]))
        {
            brace_depth++;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (c == '}' && is_at_cmd && ctrl__is_kw_delim(str[i + 1]) && brace_depth > 0)
        {
            brace_depth--;
            is_at_cmd = false;
            i++;
            continue;
        }
        if (paren_depth == 0 && brace_depth == 0 && c == '|')
        {
            if (i > 0 && str[i - 1] == '>')
            {
                i++;
                continue;
            }
            return str + i;
        }
        if (c == ';' || c == '\n' || c == '&' || c == '|')
            is_at_cmd = true;
        else if (c != ' ' && c != '\t' && c != '\r')
            is_at_cmd = false;
        i++;
    }
    return NULL;
}
static char *pipe__find_str_unquoted(char *str, const char *sub)
{
    int paren_depth = 0;
    int brace_depth = 0;
    bool is_at_cmd = true;
    usize sub_len = strlen(sub);
    for (int i = 0; str[i];)
    {
        int nxt = pipe_skip_quoted_or_subst(str, i);
        if (nxt >= 0)
        {
            i = nxt;
            is_at_cmd = false;
            continue;
        }
        char c = str[i];
        if (c == '(' && is_at_cmd)
        {
            paren_depth++;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (c == ')' && paren_depth > 0)
        {
            paren_depth--;
            is_at_cmd = false;
            i++;
            continue;
        }
        if (c == '{' && is_at_cmd && ctrl__is_kw_delim(str[i + 1]))
        {
            brace_depth++;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (c == '}' && is_at_cmd && ctrl__is_kw_delim(str[i + 1]) && brace_depth > 0)
        {
            brace_depth--;
            is_at_cmd = false;
            i++;
            continue;
        }
        if (paren_depth == 0 && brace_depth == 0 && strncmp(str + i, sub, sub_len) == 0)
            return str + i;
        if (c == ';' || c == '\n' || c == '&' || c == '|')
            is_at_cmd = true;
        else if (c != ' ' && c != '\t' && c != '\r')
            is_at_cmd = false;
        i++;
    }
    return NULL;
}
static bool is_enclosing_subshell(const char *input, int len)
{
    if (len < 2 || input[0] != '(' || input[len - 1] != ')')
        return false;
    int e = shell__find_cmdsub_end(input, 1);
    return e == len - 1;
}
static void pipe__report_open_err(const char *file, const char *mode, int err)
{
    int e = (errno != 0) ? errno : ((err < 0) ? -err : err);
    fprintf(stderr, "sh: %s (%s): %s\n", file, mode, strerror(e));
}
static int pipe__save_fd(int target_fd)
{
    int fd = fcntl(target_fd, F_DUPFD_CLOEXEC, 512);
    if (fd < 0)
        fd = fcntl(target_fd, F_DUPFD_CLOEXEC, 64);
    return fd;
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
        close(target_fd);
    }
}
int shell__save_fd(int target_fd)
{
    return pipe__save_fd(target_fd);
}
void shell__restore_fd(int saved_fd, int target_fd)
{
    pipe__restore_fd(saved_fd, target_fd);
}
enum pipe_redir_kind
{
    REDIR_OUT_TRUNC = 0,
    REDIR_OUT_APPEND = 1,
    REDIR_IN = 2,
    REDIR_RDWR = 3,
    REDIR_OUT_ERR_TRUNC = 4,
    REDIR_OUT_ERR_APPEND = 5,
    REDIR_DUP = 6,
    REDIR_CLOSE = 7,
    REDIR_HERESTRING = 8
};
struct pipe_redir
{
    char *start_;
    char *end_;
    int target_fd_;
    int dup_fd_;
    enum pipe_redir_kind kind_;
    char filename_[PATH_MAX];
};
static char *pipe__scan_redir_word(char *scan, char *out_fn, usize cap)
{
    while (*scan == ' ' || *scan == '\t')
        scan++;
    char raw[PATH_MAX];
    usize fn = 0;
    bool has_unquoted_or_dq = false;
    while (*scan)
    {
        if (*scan == ' ' || *scan == '\t' || *scan == '<' || *scan == '>' || *scan == ';' || *scan == '\n')
            break;
        if (*scan == '\'')
        {
            scan++;
            while (*scan && *scan != '\'')
            {
                if (fn + 1 < sizeof(raw))
                    raw[fn++] = *scan;
                scan++;
            }
            if (*scan == '\'')
                scan++;
            continue;
        }
        if (*scan == '"')
        {
            has_unquoted_or_dq = true;
            int e = shell__skip_double_quote(scan, 0);
            for (int k = 1; k < e; k++)
            {
                if (scan[k] == '\\' && (scan[k + 1] == '"' || scan[k + 1] == '\\' || scan[k + 1] == '$' || scan[k + 1] == '`'))
                    k++;
                if (fn + 1 < sizeof(raw))
                    raw[fn++] = scan[k];
            }
            scan += (scan[e] ? (e + 1) : e);
            continue;
        }
        if (*scan == '$' && (scan[1] == '(' || scan[1] == '{'))
        {
            has_unquoted_or_dq = true;
            int nxt = pipe_skip_quoted_or_subst(scan, 0);
            if (nxt > 0)
            {
                for (int k = 0; k < nxt && fn + 1 < sizeof(raw); k++)
                    raw[fn++] = scan[k];
                scan += nxt;
                continue;
            }
        }
        if (*scan == '\\' && is_shell_escape_char(scan[1]))
        {
            scan++;
            if (fn + 1 < sizeof(raw))
                raw[fn++] = *scan;
            scan++;
            continue;
        }
        has_unquoted_or_dq = true;
        if (fn + 1 < sizeof(raw))
            raw[fn++] = *scan;
        scan++;
    }
    raw[fn] = '\0';
    if (has_unquoted_or_dq && (strchr(raw, '`') != NULL || strstr(raw, "$(") != NULL || strchr(raw, '$') != NULL))
        shell__expand_heredoc(raw, out_fn, (int)cap);
    else
        snprintf(out_fn, cap, "%s", raw);
    return scan;
}
static bool pipe__find_next_redir(char *input, struct pipe_redir *out)
{
    int paren_depth = 0;
    int brace_depth = 0;
    bool is_at_cmd = true;
    for (int i = 0; input[i];)
    {
        int nxt = pipe_skip_quoted_or_subst(input, i);
        if (nxt >= 0)
        {
            i = nxt;
            is_at_cmd = false;
            continue;
        }
        char *p = input + i;
        if (*p == '#' && (i == 0 || p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\n' || p[-1] == ';'))
        {
            while (input[i] && input[i] != '\n')
                i++;
            if (input[i])
                i++;
            is_at_cmd = true;
            continue;
        }
        if (*p == '[' && p[1] == '[' && is_at_cmd && ctrl__is_kw_delim(p[2]))
        {
            i += 2;
            while (input[i])
            {
                int qn = pipe_skip_quoted_or_subst(input, i);
                if (qn >= 0)
                {
                    i = qn;
                    continue;
                }
                if (input[i] == ']' && input[i + 1] == ']' && ctrl__is_kw_delim(input[i + 2]))
                {
                    i += 2;
                    break;
                }
                i++;
            }
            is_at_cmd = false;
            continue;
        }
        if (*p == '(' && is_at_cmd)
        {
            paren_depth++;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (*p == ')' && paren_depth > 0)
        {
            paren_depth--;
            is_at_cmd = false;
            i++;
            continue;
        }
        if (*p == '{' && is_at_cmd && ctrl__is_kw_delim(p[1]))
        {
            brace_depth++;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (*p == '}' && brace_depth > 0 && is_at_cmd && ctrl__is_kw_delim(p[1]))
        {
            brace_depth--;
            is_at_cmd = false;
            i++;
            continue;
        }
        if (paren_depth > 0 || brace_depth > 0)
        {
            if (*p == ';' || *p == '\n' || *p == '|' || *p == '&')
                is_at_cmd = true;
            else if (*p != ' ' && *p != '\t')
                is_at_cmd = false;
            i++;
            continue;
        }
        if (*p == '&' && p[1] == '>')
        {
            memset(out, 0, sizeof(*out));
            out->start_ = p;
            if (p[2] == '>')
            {
                out->kind_ = REDIR_OUT_ERR_APPEND;
                out->end_ = pipe__scan_redir_word(p + 3, out->filename_, sizeof(out->filename_));
            }
            else
            {
                out->kind_ = REDIR_OUT_ERR_TRUNC;
                out->end_ = pipe__scan_redir_word(p + 2, out->filename_, sizeof(out->filename_));
            }
            return true;
        }
        if (*p == '>' || *p == '<')
        {
            memset(out, 0, sizeof(*out));
            char *rstart = p;
            int tfd = (*p == '<') ? 0 : 1;
            if (p > input && p[-1] >= '0' && p[-1] <= '9')
            {
                char *ns = p - 1;
                while (ns > input && ns[-1] >= '0' && ns[-1] <= '9')
                    ns--;
                if (ns == input || ns[-1] == ' ' || ns[-1] == '\t' || ns[-1] == ';' || ns[-1] == '(' || ns[-1] == ')' || ns[-1] == '{' || ns[-1] == '}')
                {
                    int parsed = 0;
                    for (char *d = ns; d < p; d++)
                        parsed = parsed * 10 + (*d - '0');
                    if (parsed >= 0 && parsed < 1024)
                    {
                        tfd = parsed;
                        rstart = ns;
                    }
                }
            }
            out->start_ = rstart;
            out->target_fd_ = tfd;
            if (p[1] == '&')
            {
                char *q = p + 2;
                while (*q == ' ' || *q == '\t')
                    q++;
                if (*q == '-')
                {
                    out->kind_ = REDIR_CLOSE;
                    out->end_ = q + 1;
                    return true;
                }
                if (*q >= '0' && *q <= '9')
                {
                    int dfd = 0;
                    while (*q >= '0' && *q <= '9')
                    {
                        dfd = dfd * 10 + (*q - '0');
                        q++;
                    }
                    out->kind_ = REDIR_DUP;
                    out->dup_fd_ = dfd;
                    out->end_ = q;
                    return true;
                }
                if (*p == '>')
                {
                    out->kind_ = REDIR_OUT_ERR_TRUNC;
                    out->end_ = pipe__scan_redir_word(p + 2, out->filename_, sizeof(out->filename_));
                    return true;
                }
            }
            if (*p == '>' && p[1] == '>')
            {
                out->kind_ = REDIR_OUT_APPEND;
                out->end_ = pipe__scan_redir_word(p + 2, out->filename_, sizeof(out->filename_));
            }
            else if (*p == '>' && p[1] == '|')
            {
                out->kind_ = REDIR_OUT_TRUNC;
                out->end_ = pipe__scan_redir_word(p + 2, out->filename_, sizeof(out->filename_));
            }
            else if (*p == '<' && p[1] == '<' && p[2] == '<')
            {
                out->kind_ = REDIR_HERESTRING;
                out->end_ = pipe__scan_redir_word(p + 3, out->filename_, sizeof(out->filename_));
            }
            else if (*p == '<' && p[1] == '>')
            {
                out->kind_ = REDIR_RDWR;
                out->end_ = pipe__scan_redir_word(p + 2, out->filename_, sizeof(out->filename_));
            }
            else if (*p == '>')
            {
                out->kind_ = REDIR_OUT_TRUNC;
                out->end_ = pipe__scan_redir_word(p + 1, out->filename_, sizeof(out->filename_));
            }
            else
            {
                out->kind_ = REDIR_IN;
                out->end_ = pipe__scan_redir_word(p + 1, out->filename_, sizeof(out->filename_));
            }
            return true;
        }
        if (*p == ';' || *p == '\n' || *p == '|' || *p == '&')
            is_at_cmd = true;
        else if (*p != ' ' && *p != '\t')
            is_at_cmd = false;
        i++;
    }
    return false;
}
static int pipe__apply_redir(const struct pipe_redir *r, int *out_saved1, int *out_saved2)
{
    fflush(stdout);
    fflush(stderr);
    if (out_saved1)
        *out_saved1 = -1;
    if (out_saved2)
        *out_saved2 = -1;
    if (r->kind_ == REDIR_CLOSE)
    {
        if (out_saved1)
            *out_saved1 = pipe__save_fd(r->target_fd_);
        close(r->target_fd_);
        return 0;
    }
    if (r->kind_ == REDIR_DUP)
    {
        if (out_saved1)
            *out_saved1 = pipe__save_fd(r->target_fd_);
        if (dup2(r->dup_fd_, r->target_fd_) < 0)
        {
            fprintf(stderr, "shell: %d: bad file descriptor\n", r->dup_fd_);
            return -err_badf;
        }
        return 0;
    }
    if (r->kind_ == REDIR_HERESTRING)
    {
        int pfd[2];
        if (pipe(pfd) < 0)
        {
            fprintf(stderr, "shell: cannot create pipe for here-string\n");
            return -err_mfile;
        }
        usize slen = strlen(r->filename_);
        if (slen > 0)
            (void)write(pfd[1], r->filename_, slen);
        (void)write(pfd[1], "\n", 1);
        close(pfd[1]);
        if (out_saved1)
            *out_saved1 = pipe__save_fd(r->target_fd_);
        if (pfd[0] != r->target_fd_)
        {
            dup2(pfd[0], r->target_fd_);
            close(pfd[0]);
        }
        return 0;
    }
    if (r->filename_[0] == '\0')
    {
        fprintf(stderr, "The syntax of the command is incorrect.\n\n");
        return -err_inval;
    }
    int flags = O_RDONLY;
    const char *desc = "reading";
    if (r->kind_ == REDIR_OUT_TRUNC)
    {
        flags = O_WRONLY | O_CREAT | O_TRUNC;
        desc = "writing";
    }
    else if (r->kind_ == REDIR_OUT_APPEND)
    {
        flags = O_WRONLY | O_CREAT | O_APPEND;
        desc = "append writing";
    }
    else if (r->kind_ == REDIR_RDWR)
    {
        flags = O_RDWR | O_CREAT;
        desc = "read/write";
    }
    else if (r->kind_ == REDIR_OUT_ERR_TRUNC)
    {
        flags = O_WRONLY | O_CREAT | O_TRUNC;
        desc = "writing (stdout+stderr)";
    }
    else if (r->kind_ == REDIR_OUT_ERR_APPEND)
    {
        flags = O_WRONLY | O_CREAT | O_APPEND;
        desc = "append writing (stdout+stderr)";
    }
    int fd = -1;
    if (r->kind_ == REDIR_IN && is_shell_heredoc_path(r->filename_))
    {
        fd = shell__open_heredoc_fd(r->filename_);
    }
    else
    {
        fd = (r->kind_ == REDIR_IN) ? open(r->filename_, flags) : open(r->filename_, flags, 0644);
    }
    if (fd < 0)
    {
        pipe__report_open_err(r->filename_, desc, fd);
        return -err_noent;
    }
    if (r->kind_ == REDIR_OUT_ERR_TRUNC || r->kind_ == REDIR_OUT_ERR_APPEND)
    {
        if (out_saved1)
            *out_saved1 = pipe__save_fd(1);
        if (out_saved2)
            *out_saved2 = pipe__save_fd(2);
        dup2(fd, 1);
        dup2(fd, 2);
        if (fd != 1 && fd != 2)
            close(fd);
        return 0;
    }
    if (out_saved1)
        *out_saved1 = pipe__save_fd(r->target_fd_);
    if (fd != r->target_fd_)
    {
        dup2(fd, r->target_fd_);
        close(fd);
    }
    return 0;
}
int shell__apply_tail_redirs(char *tail_str, int saved_fds[SHELL_MAX_TAIL_REDIRS], int target_fds[SHELL_MAX_TAIL_REDIRS], int *out_cnt, char **out_rest)
{
    *out_cnt = 0;
    char *p = tail_str;
    while (*p == ' ' || *p == '\t')
        p++;
    int li = 0;
    while (p[li])
    {
        int nxt = pipe_skip_quoted_or_subst(p, li);
        if (nxt >= 0)
        {
            li = nxt;
            continue;
        }
        if (p[li] == ';' || (p[li] == '&' && p[li + 1] == '&') ||
            (p[li] == '|' && (li == 0 || p[li - 1] != '>')))
            break;
        li++;
    }
    char *limit = p + li;
    char saved_ch = *limit;
    *limit = '\0';
    struct pipe_redir r;
    while (*out_cnt < SHELL_MAX_TAIL_REDIRS - 2 && pipe__find_next_redir(p, &r))
    {
        for (char *clr = r.start_; clr < r.end_; clr++)
            *clr = ' ';
        int s1 = -1;
        int s2 = -1;
        int rc = pipe__apply_redir(&r, &s1, &s2);
        if (rc < 0)
        {
            *limit = saved_ch;
            if (s1 >= 0)
                close(s1);
            if (s2 >= 0)
                close(s2);
            shell__restore_tail_redirs(saved_fds, target_fds, *out_cnt);
            *out_cnt = 0;
            *out_rest = limit;
            return rc;
        }
        if (r.kind_ == REDIR_OUT_ERR_TRUNC || r.kind_ == REDIR_OUT_ERR_APPEND)
        {
            saved_fds[*out_cnt] = s1;
            target_fds[*out_cnt] = 1;
            (*out_cnt)++;
            saved_fds[*out_cnt] = s2;
            target_fds[*out_cnt] = 2;
            (*out_cnt)++;
        }
        else
        {
            saved_fds[*out_cnt] = s1;
            target_fds[*out_cnt] = r.target_fd_;
            (*out_cnt)++;
        }
    }
    *limit = saved_ch;
    *out_rest = limit;
    return 0;
}
void shell__restore_tail_redirs(const int saved_fds[SHELL_MAX_TAIL_REDIRS], const int target_fds[SHELL_MAX_TAIL_REDIRS], int cnt)
{
    fflush(stdout);
    fflush(stderr);
    for (int i = cnt - 1; i >= 0; i--)
        pipe__restore_fd(saved_fds[i], target_fds[i]);
}
int shell__exec_replace(int argc, char **argv)
{
    if (argc <= 0 || !argv || !argv[0] || !argv[0][0])
        return 0;
    char exec_path[PATH_MAX];
    if (!shell__resolve_exec_path(argv[0], exec_path, sizeof(exec_path)))
    {
        fprintf(stderr, "sh: exec: %s: not found\n", argv[0]);
        return 127;
    }
    extern char **environ;
    execve(exec_path, argv, environ);
    int saved_err = errno;
    if (saved_err == ENOEXEC)
    {
        char **sh_argv = (char **)malloc(((usize)argc + 3) * sizeof(char *));
        if (sh_argv)
        {
            sh_argv[0] = (char *)"sh";
            sh_argv[1] = exec_path;
            for (int i = 1; i < argc; i++)
                sh_argv[i + 1] = argv[i];
            sh_argv[argc + 1] = NULL;
            execve("/System/shell.elf", sh_argv, environ);
            saved_err = errno;
            free(sh_argv);
        }
    }
    fprintf(stderr, "sh: exec: %s: %s\n", argv[0], strerror(saved_err));
    return (saved_err == EACCES || saved_err == ENOEXEC) ? 126 : 127;
}
static int pipe__exec_builtin(char *rest)
{
    struct pipe_redir r;
    while (pipe__find_next_redir(rest, &r))
    {
        for (char *clr = r.start_; clr < r.end_; clr++)
            *clr = ' ';
        int rc = pipe__apply_redir(&r, NULL, NULL);
        if (rc < 0)
            return 1;
    }
    while (*rest == ' ' || *rest == '\t')
        rest++;
    if (*rest == '\0')
        return 0;
    char *cmd_exp = (char *)malloc(SHELL_LINE_MAX);
    char *var_exp = (char *)malloc(SHELL_LINE_MAX);
    char *glob_exp = (char *)malloc(SHELL_LINE_MAX);
    char *arg_buf = (char *)malloc(SHELL_LINE_MAX);
    char **argv = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
    if (!cmd_exp || !var_exp || !glob_exp || !arg_buf || !argv)
    {
        free(cmd_exp);
        free(var_exp);
        free(glob_exp);
        free(arg_buf);
        free(argv);
        return 1;
    }
    shell__expand_braces(rest, cmd_exp, SHELL_LINE_MAX);
    shell__expand_vars(cmd_exp, var_exp, SHELL_LINE_MAX);
    shell__expand_globs(var_exp, glob_exp, SHELL_LINE_MAX);
    int argc = shell__split_argv(glob_exp, arg_buf, SHELL_LINE_MAX, argv, SHELL_MAX_ARGS);
    int rc = (argc > 0) ? shell__exec_replace(argc, argv) : 0;
    free(cmd_exp);
    free(var_exp);
    free(glob_exp);
    free(arg_buf);
    free(argv);
    return rc;
}
static void pipe__strip_comment(char *s)
{
    int paren = 0;
    int brace = 0;
    bool is_at_cmd = true;
    for (int i = 0; s[i];)
    {
        int nxt = pipe_skip_quoted_or_subst(s, i);
        if (nxt >= 0)
        {
            i = nxt;
            is_at_cmd = false;
            continue;
        }
        char c = s[i];
        if (c == '(' && is_at_cmd)
        {
            paren++;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (c == ')' && paren > 0)
        {
            paren--;
            is_at_cmd = false;
            i++;
            continue;
        }
        if (c == '{' && is_at_cmd && ctrl__is_kw_delim(s[i + 1]))
        {
            brace++;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (c == '}' && is_at_cmd && ctrl__is_kw_delim(s[i + 1]) && brace > 0)
        {
            brace--;
            is_at_cmd = false;
            i++;
            continue;
        }
        if (paren == 0 && brace == 0 && c == '#' &&
            (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t'))
        {
            s[i] = '\0';
            break;
        }
        if (c == ';' || c == '\n' || c == '&' || c == '|')
            is_at_cmd = true;
        else if (c != ' ' && c != '\t' && c != '\r')
            is_at_cmd = false;
        i++;
    }
}
static int pipe__exec_cmd_core(char *input, bool should_try_ctrl)
{
    if (should_try_ctrl)
    {
        int ctrl_rc = 0;
        if (shell__try_posix_ctrl(input, &ctrl_rc))
            return ctrl_rc;
    }
    while (*input == ' ' || *input == '\t' || *input == '\n')
        input++;
    if (input[0] == '!' && (input[1] == ' ' || input[1] == '\t'))
    {
        int rc = pipe__exec_cmd_core(input + 2, should_try_ctrl);
        int neg = (rc == 0) ? 1 : 0;
        shell_last_exit__ = neg;
        return neg;
    }
    pipe__strip_comment(input);
    while (*input == ' ' || *input == '\t' || *input == '\n')
        input++;
    if (!*input)
        return 0;
    int op = 0;
    char *op_ptr = shell__find_chain_op(input, &op);
    if (op_ptr)
    {
        *op_ptr = '\0';
        char *cmd1 = input;
        char *cmd2 = op_ptr + (op == 1 || op == 4 ? 1 : 2);
        while (*cmd2 == ' ' || *cmd2 == '\t' || *cmd2 == '\n')
            cmd2++;
        int ret = 0;
        if (op == 4)
        {
            while (*cmd1 == ' ')
                cmd1++;
            if (pipe__find_str_unquoted(cmd1, "|") || pipe__find_str_unquoted(cmd1, ">") || pipe__find_str_unquoted(cmd1, "<"))
            {
                fflush(stdout);
                fflush(stderr);
                int pid = fork();
                if (pid == 0)
                {
                    is_shell_interactive__ = false;
                    setpgid(0, 0);
                    extern char **environ;
                    char *sh_argv[4] = {(char *)"sh", (char *)"-c", cmd1, NULL};
                    execve("/System/shell.elf", sh_argv, environ);
                    _exit(127);
                }
                if (pid > 0)
                {
                    setpgid(pid, pid);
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
            bool was_errexit = shell_errexit__;
            if (op == 2 || op == 3)
                shell_errexit__ = false;
            ret = shell__exec_cmd(cmd1);
            if (op == 2 || op == 3)
                shell_errexit__ = was_errexit;
            shell_last_exit__ = shell__normalize_exit(ret);
            if (has_shell_exit__ || shell_loop_ctrl__ != 0)
                return ret;
            if (op == 1)
            {
                if (shell_errexit__ && shell_last_exit__ != 0)
                    return ret;
                if (*cmd2)
                    ret = shell__exec_cmd(cmd2);
            }
            else if (op == 2 && shell_last_exit__ == 0 && *cmd2)
                ret = shell__exec_cmd(cmd2);
            else if (op == 3 && shell_last_exit__ != 0 && *cmd2)
                ret = shell__exec_cmd(cmd2);
        }
        return ret;
    }
    char *pipe_ptr = pipe__find_pipe_unquoted(input);
    if (pipe_ptr)
    {
        if (is_shell_interactive__)
        {
            fflush(stdout);
            fflush(stderr);
            int job_pid = fork();
            if (job_pid == 0)
            {
                is_shell_interactive__ = false;
                is_shell_reset_child_sigs__ = true;
                setpgid(0, 0);
                if (isatty(0))
                    tcsetpgrp(0, getpid());
                signal(SIGINT, SIG_IGN);
                signal(SIGQUIT, SIG_IGN);
                signal(SIGTSTP, SIG_DFL);
                signal(SIGTTIN, SIG_IGN);
                signal(SIGTTOU, SIG_IGN);
                int rc = pipe__exec_cmd_core(input, should_try_ctrl);
                fflush(stdout);
                _exit(has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc));
            }
            if (job_pid > 0)
            {
                setpgid(job_pid, job_pid);
                int self_pgrp = getpgrp();
                if (isatty(0))
                    tcsetpgrp(0, job_pid);
                int st = 0;
                int wr = -1;
                for (;;)
                {
                    wr = waitpid(job_pid, &st, WUNTRACED);
                    if (wr < 0 && errno == EINTR)
                        continue;
                    break;
                }
                if (isatty(0) && self_pgrp > 0)
                    tcsetpgrp(0, self_pgrp);
                if (wr < 0)
                    return -err_io;
                if (WIFEXITED(st))
                    return WEXITSTATUS(st);
                if (WIFSIGNALED(st))
                    return 128 + WTERMSIG(st);
                if (WIFSTOPPED(st))
                {
                    jobs__add_stopped(job_pid, input);
                    return 128 + WSTOPSIG(st);
                }
                return st;
            }
            return -err_again;
        }
        *pipe_ptr = '\0';
        char *cmd1 = input;
        char *cmd2 = pipe_ptr + 1;
        while (*cmd2 == ' ' || *cmd2 == '\t')
            cmd2++;
        int pipefd[2];
        if (pipe(pipefd) == 0)
        {
            fflush(stdout);
            fflush(stderr);
            int pid1 = fork();
            if (pid1 == 0)
            {
                is_shell_interactive__ = false;
                if (is_shell_reset_child_sigs__ && !pipe__find_pipe_unquoted(cmd1))
                {
                    is_shell_reset_child_sigs__ = false;
                    signal(SIGINT, SIG_DFL);
                    signal(SIGQUIT, SIG_DFL);
                    signal(SIGTSTP, SIG_DFL);
                    signal(SIGTTIN, SIG_DFL);
                    signal(SIGTTOU, SIG_DFL);
                }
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
            fflush(stdout);
            fflush(stderr);
            pipe__restore_fd(saved_stdin, 0);
            int left_rc = 0;
            if (pid1 > 0)
            {
                int st = 0;
                for (;;)
                {
                    int wr = waitpid(pid1, &st, 0);
                    if (wr < 0 && errno == EINTR)
                        continue;
                    break;
                }
                if (WIFEXITED(st))
                    left_rc = WEXITSTATUS(st);
                else if (WIFSIGNALED(st))
                    left_rc = 128 + WTERMSIG(st);
            }
            if (is_shell_pipefail__)
            {
                int right_rc = shell__normalize_exit(err);
                if (right_rc != 0)
                    return right_rc;
                if (left_rc != 0)
                    return left_rc;
                return 0;
            }
            return err;
        }
        return 1;
    }
    if (strcmp(input, "exec") == 0)
        return 0;
    if (has_prefix(input, "exec ") || has_prefix(input, "exec\t"))
        return pipe__exec_builtin(input + 4);
    struct pipe_redir r;
    if (pipe__find_next_redir(input, &r))
    {
        for (char *clr = r.start_; clr < r.end_; clr++)
            *clr = ' ';
        int saved1 = -1;
        int saved2 = -1;
        int arc = pipe__apply_redir(&r, &saved1, &saved2);
        if (arc < 0)
        {
            if (saved1 >= 0)
                close(saved1);
            if (saved2 >= 0)
                close(saved2);
            return arc;
        }
        int err = pipe__exec_cmd_core(input, should_try_ctrl);
        fflush(stdout);
        fflush(stderr);
        if (r.kind_ == REDIR_OUT_ERR_TRUNC || r.kind_ == REDIR_OUT_ERR_APPEND)
        {
            pipe__restore_fd(saved1, 1);
            pipe__restore_fd(saved2, 2);
        }
        else
        {
            pipe__restore_fd(saved1, r.target_fd_);
        }
        return err;
    }
    int len = (int)strlen(input);
    while (len > 0 && (input[len - 1] == ' ' || input[len - 1] == '\t' || input[len - 1] == '\n'))
        input[--len] = '\0';
    if (is_enclosing_subshell(input, len))
    {
        bool is_jobctl = is_shell_interactive__;
        input[len - 1] = '\0';
        fflush(stdout);
        fflush(stderr);
        int pid = fork();
        if (pid == 0)
        {
            bool should_reset_sigs = is_jobctl || is_shell_reset_child_sigs__;
            is_shell_interactive__ = false;
            is_shell_reset_child_sigs__ = false;
            if (is_jobctl)
            {
                setpgid(0, 0);
                if (isatty(0))
                    tcsetpgrp(0, getpid());
            }
            if (should_reset_sigs)
            {
                signal(SIGINT, SIG_DFL);
                signal(SIGQUIT, SIG_DFL);
                signal(SIGTSTP, SIG_DFL);
                signal(SIGTTIN, SIG_DFL);
                signal(SIGTTOU, SIG_DFL);
            }
            int rc = shell__exec_posix_block(input + 1);
            fflush(stdout);
            _exit(has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc));
        }
        if (pid > 0)
        {
            int self_pgrp = is_jobctl ? getpgrp() : 0;
            if (is_jobctl)
            {
                setpgid(pid, pid);
                if (isatty(0))
                    tcsetpgrp(0, pid);
            }
            int st = 0;
            int wr = -1;
            for (;;)
            {
                wr = waitpid(pid, &st, is_jobctl ? WUNTRACED : 0);
                if (wr < 0 && errno == EINTR)
                    continue;
                break;
            }
            if (is_jobctl && isatty(0) && self_pgrp > 0)
                tcsetpgrp(0, self_pgrp);
            if (wr < 0)
                return -err_io;
            if (WIFEXITED(st))
                return WEXITSTATUS(st);
            if (WIFSIGNALED(st))
                return 128 + WTERMSIG(st);
            if (is_jobctl && WIFSTOPPED(st))
            {
                jobs__add_stopped(pid, input + 1);
                return 128 + WSTOPSIG(st);
            }
            return -err_io;
        }
        return -err_again;
    }
    return shell__exec_one(input);
}
int shell__exec_cmd(char *input)
{
    return pipe__exec_cmd_core(input, true);
}
int shell__exec_cmd_single(char *input)
{
    return pipe__exec_cmd_core(input, false);
}

// end