// posix_ctrl.c
// last updated: 26/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
bool is_shell_interactive__ = false;
bool shell_errexit__ = false;
bool is_shell_nounset__ = false;
bool is_shell_xtrace__ = false;
bool is_shell_noglob__ = false;
bool is_shell_pipefail__ = false;
bool has_shell_nounset_err__ = false;
int shell_loop_ctrl__ = 0;
bool shell_func_returning__ = false;
int shell_func_retcode__ = 0;
int shell_lineno__ = 1;
const char *shell_arg0__ = "shell";
char **shell_pos_argv__ = NULL;
int shell_pos_argc__ = 0;
void shell__fmt_opt_flags(char *out_buf, usize cap)
{
    if (!out_buf || cap == 0)
        return;
    usize p = 0;
    if (shell_errexit__ && p + 1 < cap)
        out_buf[p++] = 'e';
    if (is_shell_noglob__ && p + 1 < cap)
        out_buf[p++] = 'f';
    if (is_shell_nounset__ && p + 1 < cap)
        out_buf[p++] = 'u';
    if (is_shell_xtrace__ && p + 1 < cap)
        out_buf[p++] = 'x';
    out_buf[p] = '\0';
}
bool shell__set_opt_by_name(const char *name, bool is_on)
{
    if (!name)
        return false;
    if (strcmp(name, "errexit") == 0)
    {
        shell_errexit__ = is_on;
        return true;
    }
    if (strcmp(name, "nounset") == 0)
    {
        is_shell_nounset__ = is_on;
        return true;
    }
    if (strcmp(name, "xtrace") == 0)
    {
        is_shell_xtrace__ = is_on;
        return true;
    }
    if (strcmp(name, "noglob") == 0)
    {
        is_shell_noglob__ = is_on;
        return true;
    }
    if (strcmp(name, "pipefail") == 0)
    {
        is_shell_pipefail__ = is_on;
        return true;
    }
    if (strcmp(name, "posix") == 0)
        return true;
    return false;
}
void shell__print_opts(bool is_reusable)
{
    struct opt_row
    {
        const char *name_;
        bool is_on_;
    };
    struct opt_row rows[] = {
        {"errexit", shell_errexit__},
        {"noglob", is_shell_noglob__},
        {"nounset", is_shell_nounset__},
        {"pipefail", is_shell_pipefail__},
        {"xtrace", is_shell_xtrace__}};
    for (usize i = 0; i < sizeof(rows) / sizeof(rows[0]); i++)
    {
        if (is_reusable)
            printf("set %co %s\n", rows[i].is_on_ ? '-' : '+', rows[i].name_);
        else
            printf("%-16s%s\n", rows[i].name_, rows[i].is_on_ ? "on" : "off");
    }
}
int shell__normalize_exit(int rc)
{
    if (rc == 999)
        return shell_exit_code__;
    if (rc >= 0)
        return rc & 0xFF;
    if (rc == -err_noent)
        return 127;
    if (rc == -err_acces || rc == -err_noexec)
        return 126;
    return 1;
}
bool ctrl__is_kw_delim(char c)
{
    return c == '\0' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ';' || c == '&' || c == '|' || c == '(' || c == ')';
}
bool ctrl__is_kw_at(const char *s, int pos, const char *kw)
{
    usize klen = strlen(kw);
    if (pos > 0 && !ctrl__is_kw_delim(s[pos - 1]))
        return false;
    if (strncmp(s + pos, kw, klen) != 0)
        return false;
    return ctrl__is_kw_delim(s[pos + (int)klen]);
}
char *ctrl__dup_slice(const char *s, int start, int end)
{
    while (start < end && (s[start] == ' ' || s[start] == '\t' || s[start] == '\n' || s[start] == '\r' || s[start] == ';'))
        start++;
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\n' || s[end - 1] == '\r' || s[end - 1] == ';'))
        end--;
    usize len = (usize)(end - start);
    char *out = (char *)malloc(len + 1);
    if (!out)
        return NULL;
    if (len > 0)
        memcpy(out, s + start, len);
    out[len] = '\0';
    return out;
}
static int ctrl_skip_quoted_or_subst(const char *s, int i)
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
static int ctrl__scan_kw(const char *s, int pos, const char *const *targets, int ntargets, int *out_which, int chain_mode, int *out_op)
{
    int brace = 0;
    u8 blk_stack[512];
    int blk_top = 0;
    int last_andor = -1;
    int last_andor_op = 0;
    bool is_chain = (chain_mode != 0);
    bool is_case_scan = (!is_chain && ntargets == 1 && strcmp(targets[0], "esac") == 0);
    bool is_paren_scan = (!is_chain && ntargets == 1 && strcmp(targets[0], ")") == 0);
    if (is_case_scan)
        blk_stack[blk_top++] = 3;
    else if (is_paren_scan)
        blk_stack[blk_top++] = 5;
    bool is_at_cmd = true;
    for (int i = pos; s[i];)
    {
        int nxt = ctrl_skip_quoted_or_subst(s, i);
        if (nxt >= 0)
        {
            i = nxt;
            is_at_cmd = false;
            continue;
        }
        char c = s[i];
        u8 top_blk = (blk_top > 0) ? blk_stack[blk_top - 1] : 0;
        if (top_blk == 6)
        {
            if (c == ']' && s[i + 1] == ']' && ctrl__is_kw_delim(s[i + 2]))
            {
                blk_top--;
                i += 2;
                is_at_cmd = false;
                continue;
            }
            i++;
            continue;
        }
        if (c == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\n' || s[i - 1] == ';'))
        {
            while (s[i] && s[i] != '\n')
                i++;
            if (s[i])
                i++;
            is_at_cmd = true;
            continue;
        }
        if (top_blk == 3)
        {
            if (c == ')')
            {
                blk_stack[blk_top - 1] = 4;
                is_at_cmd = true;
                i++;
                continue;
            }
            if (c == '(' || c == '|' || c == ' ' || c == '\t' || c == '\n' || c == '\r')
            {
                if (c == '\n' || c == '(')
                    is_at_cmd = true;
                i++;
                continue;
            }
            if (is_at_cmd && ctrl__is_kw_at(s, i, "esac"))
            {
                if (is_case_scan && blk_top == 1 && brace == 0)
                {
                    if (out_which)
                        *out_which = 0;
                    return i;
                }
                blk_top--;
                i += 4;
                is_at_cmd = false;
                continue;
            }
            is_at_cmd = false;
            i++;
            continue;
        }
        if (c == '[' && s[i + 1] == '[' && is_at_cmd && ctrl__is_kw_delim(s[i + 2]))
        {
            if (blk_top < 512)
                blk_stack[blk_top++] = 6;
            i += 2;
            is_at_cmd = false;
            continue;
        }
        if (c == '(' && is_at_cmd)
        {
            if (blk_top < 512)
                blk_stack[blk_top++] = 5;
            is_at_cmd = true;
            i++;
            continue;
        }
        if (c == '(' && !is_at_cmd)
        {
            int la = i + 1;
            while (s[la] == ' ' || s[la] == '\t')
                la++;
            if (s[la] == ')')
            {
                i = la + 1;
                is_at_cmd = true;
                continue;
            }
        }
        if (c == ')' && top_blk == 5)
        {
            if (is_paren_scan && blk_top == 1 && brace == 0)
            {
                if (out_which)
                    *out_which = 0;
                return i;
            }
            blk_top--;
            is_at_cmd = true;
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
        if (c == '}' && is_at_cmd && ctrl__is_kw_delim(s[i + 1]))
        {
            if (blk_top == 0 && brace == 0)
            {
                for (int t = 0; t < ntargets; t++)
                {
                    if (strcmp(targets[t], "}") == 0)
                    {
                        if (out_which)
                            *out_which = t;
                        return i;
                    }
                }
            }
            if (brace > 0)
                brace--;
            i++;
            continue;
        }
        if (c == ';' && s[i + 1] == ';' && top_blk == 4)
        {
            blk_stack[blk_top - 1] = 3;
            i += 2;
            is_at_cmd = true;
            continue;
        }
        if (c == ';' || c == '\n' || c == '|' || c == '&')
        {
            if (is_chain && blk_top == 0 && brace == 0)
            {
                if (c == ';')
                {
                    *out_op = 1;
                    return i;
                }
                if (c == '&' && s[i + 1] == '&')
                {
                    if (chain_mode == 2)
                    {
                        *out_op = 2;
                        return i;
                    }
                    last_andor = i;
                    last_andor_op = 2;
                    i += 2;
                    is_at_cmd = true;
                    continue;
                }
                if (c == '&')
                {
                    if ((i > pos && (s[i - 1] == '>' || s[i - 1] == '<')) || s[i + 1] == '>')
                    {
                        i++;
                        continue;
                    }
                    *out_op = 4;
                    return i;
                }
                if (c == '|' && s[i + 1] == '|')
                {
                    if (chain_mode == 2)
                    {
                        *out_op = 3;
                        return i;
                    }
                    last_andor = i;
                    last_andor_op = 3;
                    i += 2;
                    is_at_cmd = true;
                    continue;
                }
                if (c == '|' && i > pos && s[i - 1] == '>')
                {
                    i++;
                    continue;
                }
            }
            is_at_cmd = true;
            i++;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r')
        {
            i++;
            continue;
        }
        if (top_blk == 2 && ctrl__is_kw_at(s, i, "in"))
        {
            blk_stack[blk_top - 1] = 3;
            i += 2;
            is_at_cmd = true;
            continue;
        }
        if (is_at_cmd)
        {
            if (is_case_scan && blk_top == 1 && brace == 0 && ctrl__is_kw_at(s, i, "esac"))
            {
                if (out_which)
                    *out_which = 0;
                return i;
            }
            if (!is_chain && blk_top == 0 && brace == 0)
            {
                for (int t = 0; t < ntargets; t++)
                {
                    if (ctrl__is_kw_at(s, i, targets[t]))
                    {
                        if (out_which)
                            *out_which = t;
                        return i;
                    }
                }
            }
            if (c == '!' && ctrl__is_kw_delim(s[i + 1]))
            {
                is_at_cmd = true;
                i++;
                continue;
            }
            if (ctrl__is_kw_at(s, i, "if") || ctrl__is_kw_at(s, i, "while") || ctrl__is_kw_at(s, i, "until"))
            {
                int klen = ctrl__is_kw_at(s, i, "if") ? 2 : 5;
                if (s[i + klen] != ')')
                {
                    if (blk_top < 512)
                        blk_stack[blk_top++] = 1;
                    i += klen;
                    is_at_cmd = true;
                    continue;
                }
            }
            if (ctrl__is_kw_at(s, i, "for"))
            {
                if (s[i + 3] != ')')
                {
                    if (blk_top < 512)
                        blk_stack[blk_top++] = 1;
                    i += 3;
                    is_at_cmd = false;
                    continue;
                }
            }
            if (ctrl__is_kw_at(s, i, "case"))
            {
                if (s[i + 4] != ')')
                {
                    if (blk_top < 512)
                        blk_stack[blk_top++] = 2;
                    i += 4;
                    is_at_cmd = false;
                    continue;
                }
            }
            if (ctrl__is_kw_at(s, i, "fi") || ctrl__is_kw_at(s, i, "done") || ctrl__is_kw_at(s, i, "esac"))
            {
                int klen = ctrl__is_kw_at(s, i, "fi") ? 2 : 4;
                if (blk_top > 0 && blk_stack[blk_top - 1] != 5)
                    blk_top--;
                i += klen;
                is_at_cmd = false;
                continue;
            }
            if (ctrl__is_kw_at(s, i, "then") || ctrl__is_kw_at(s, i, "else") || ctrl__is_kw_at(s, i, "elif") || ctrl__is_kw_at(s, i, "do"))
            {
                while (s[i] && !ctrl__is_kw_delim(s[i]))
                    i++;
                is_at_cmd = true;
                continue;
            }
        }
        is_at_cmd = false;
        i++;
    }
    if (is_chain && last_andor >= 0)
    {
        *out_op = last_andor_op;
        return last_andor;
    }
    return -1;
}
int ctrl__find_kw(const char *s, int pos, const char *const *targets, int ntargets, int *out_which)
{
    return ctrl__scan_kw(s, pos, targets, ntargets, out_which, 0, NULL);
}
char *shell__find_chain_op(char *str, int *out_op)
{
    if (!str || !out_op)
        return NULL;
    int idx = ctrl__scan_kw(str, 0, NULL, 0, NULL, 1, out_op);
    return (idx >= 0) ? (str + idx) : NULL;
}
static int ctrl__find_compound_end(const char *s)
{
    if (ctrl__is_kw_at(s, 0, "if"))
    {
        static const char *const k[] = {"fi"};
        int p = ctrl__find_kw(s, 2, k, 1, NULL);
        return (p >= 0) ? (p + 2) : -1;
    }
    if (ctrl__is_kw_at(s, 0, "for"))
    {
        static const char *const k[] = {"done"};
        int p = ctrl__find_kw(s, 3, k, 1, NULL);
        return (p >= 0) ? (p + 4) : -1;
    }
    if (ctrl__is_kw_at(s, 0, "while") || ctrl__is_kw_at(s, 0, "until"))
    {
        static const char *const k[] = {"done"};
        int p = ctrl__find_kw(s, 5, k, 1, NULL);
        return (p >= 0) ? (p + 4) : -1;
    }
    if (ctrl__is_kw_at(s, 0, "case"))
    {
        static const char *const k[] = {"esac"};
        int p = ctrl__find_kw(s, 4, k, 1, NULL);
        return (p >= 0) ? (p + 4) : -1;
    }
    if (s[0] == '{' && ctrl__is_kw_delim(s[1]))
    {
        static const char *const k[] = {"}"};
        int p = ctrl__find_kw(s, 1, k, 1, NULL);
        return (p >= 0) ? (p + 1) : -1;
    }
    if (s[0] == '[' && s[1] == '[' && ctrl__is_kw_delim(s[2]))
    {
        int i = 2;
        while (s[i])
        {
            int nxt = ctrl_skip_quoted_or_subst(s, i);
            if (nxt >= 0)
            {
                i = nxt;
                continue;
            }
            if (s[i] == ']' && s[i + 1] == ']' && ctrl__is_kw_delim(s[i + 2]))
                return i + 2;
            i++;
        }
        return -1;
    }
    if (s[0] == '(')
    {
        static const char *const k[] = {")"};
        int p = ctrl__find_kw(s, 1, k, 1, NULL);
        return (p >= 0) ? (p + 1) : -1;
    }
    return -1;
}
static int ctrl__exec_compound_head(const char *head)
{
    if (ctrl__is_kw_at(head, 0, "if"))
        return ctrl__exec_if(head);
    if (ctrl__is_kw_at(head, 0, "for"))
        return ctrl__exec_for(head);
    if (ctrl__is_kw_at(head, 0, "while"))
        return ctrl__exec_while(head, false);
    if (ctrl__is_kw_at(head, 0, "until"))
        return ctrl__exec_while(head, true);
    if (ctrl__is_kw_at(head, 0, "case"))
        return ctrl__exec_case(head);
    if (head[0] == '[' && head[1] == '[' && ctrl__is_kw_delim(head[2]))
    {
        int hlen = (int)strlen(head);
        char *inner = ctrl__dup_slice(head, 2, hlen - 2);
        int rc = shell__exec_ext_test(inner ? inner : "");
        free(inner);
        return rc;
    }
    if (head[0] == '{')
    {
        int hlen = (int)strlen(head);
        char *inner = ctrl__dup_slice(head, 1, hlen - 1);
        int rc = inner ? shell__exec_posix_block(inner) : 0;
        free(inner);
        return rc;
    }
    if (head[0] == '(')
    {
        int hlen = (int)strlen(head);
        char *inner = ctrl__dup_slice(head, 1, hlen - 1);
        fflush(stdout);
        fflush(stderr);
        int pid = fork();
        if (pid == 0)
        {
            is_shell_interactive__ = false;
            int rc = inner ? shell__exec_posix_block(inner) : 0;
            free(inner);
            fflush(stdout);
            _exit(has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(rc));
        }
        free(inner);
        if (pid > 0)
        {
            int st = 0;
            waitpid(pid, &st, 0);
            if (WIFEXITED(st))
                return WEXITSTATUS(st);
            if (WIFSIGNALED(st))
                return 128 + WTERMSIG(st);
            return 1;
        }
        return 1;
    }
    return 0;
}
static char *ctrl__find_tail_pipe(char *s)
{
    for (int i = 0; s[i];)
    {
        int nxt = ctrl_skip_quoted_or_subst(s, i);
        if (nxt >= 0)
        {
            i = nxt;
            continue;
        }
        if (s[i] == ';' || (s[i] == '&' && s[i + 1] == '&') || (s[i] == '|' && s[i + 1] == '|'))
            return NULL;
        if (s[i] == '|' && (i == 0 || s[i - 1] != '>'))
            return s + i;
        i++;
    }
    return NULL;
}
static int ctrl__exec_compound_tail(char *input, int cend)
{
    int tail = cend;
    while (input[tail] == ' ' || input[tail] == '\t')
        tail++;
    char *pipe_pos = ctrl__find_tail_pipe(input + tail);
    if (pipe_pos)
    {
        *pipe_pos = '\0';
        char *rhs = pipe_pos + 1;
        while (*rhs == ' ' || *rhs == '\t' || *rhs == '\n')
            rhs++;
        char *head = ctrl__dup_slice(input, 0, cend);
        if (!head)
            return 1;
        int pipefd[2];
        if (pipe(pipefd) < 0)
        {
            free(head);
            return 1;
        }
        fflush(stdout);
        fflush(stderr);
        int pid = fork();
        if (pid == 0)
        {
            is_shell_interactive__ = false;
            close(pipefd[0]);
            dup2(pipefd[1], 1);
            close(pipefd[1]);
            int saved_fds[SHELL_MAX_TAIL_REDIRS];
            int target_fds[SHELL_MAX_TAIL_REDIRS];
            int redir_cnt = 0;
            char *dummy_rest = input + tail;
            if (input[tail] != '\0')
            {
                if (shell__apply_tail_redirs(input + tail, saved_fds, target_fds, &redir_cnt, &dummy_rest) < 0)
                    _exit(1);
            }
            int crc = ctrl__exec_compound_head(head);
            free(head);
            fflush(stdout);
            _exit(has_shell_exit__ ? shell_exit_code__ : shell__normalize_exit(crc));
        }
        free(head);
        close(pipefd[1]);
        int saved_stdin = shell__save_fd(0);
        dup2(pipefd[0], 0);
        close(pipefd[0]);
        int rc = shell__exec_cmd(rhs);
        fflush(stdout);
        fflush(stderr);
        shell__restore_fd(saved_stdin, 0);
        int left_rc = 0;
        if (pid > 0)
        {
            int st = 0;
            waitpid(pid, &st, 0);
            if (WIFEXITED(st))
                left_rc = WEXITSTATUS(st);
            else if (WIFSIGNALED(st))
                left_rc = 128 + WTERMSIG(st);
        }
        rc = shell__normalize_exit(rc);
        if (is_shell_pipefail__ && rc == 0 && left_rc != 0)
            rc = left_rc;
        shell_last_exit__ = rc;
        return rc;
    }
    int saved_fds[SHELL_MAX_TAIL_REDIRS];
    int target_fds[SHELL_MAX_TAIL_REDIRS];
    int redir_cnt = 0;
    char *after_redirs = input + tail;
    if (input[tail] != '\0' && input[tail] != ';' && !(input[tail] == '&' && input[tail + 1] == '&') && !(input[tail] == '|' && input[tail + 1] == '|'))
    {
        if (shell__apply_tail_redirs(input + tail, saved_fds, target_fds, &redir_cnt, &after_redirs) < 0)
            return 1;
    }
    char *head = ctrl__dup_slice(input, 0, cend);
    if (!head)
    {
        shell__restore_tail_redirs(saved_fds, target_fds, redir_cnt);
        return 1;
    }
    int rc = ctrl__exec_compound_head(head);
    free(head);
    shell__restore_tail_redirs(saved_fds, target_fds, redir_cnt);
    rc = shell__normalize_exit(rc);
    shell_last_exit__ = rc;
    if (has_shell_exit__ || shell_loop_ctrl__ != 0)
        return rc;
    while (*after_redirs)
    {
        while (*after_redirs == ' ' || *after_redirs == '\t' || *after_redirs == '\n')
            after_redirs++;
        if (after_redirs[0] == ';')
        {
            if (shell_errexit__ && rc != 0)
                break;
            if (after_redirs[1])
                rc = shell__exec_posix_block(after_redirs + 1);
            break;
        }
        if ((after_redirs[0] == '&' && after_redirs[1] == '&') || (after_redirs[0] == '|' && after_redirs[1] == '|'))
        {
            bool is_and = (after_redirs[0] == '&');
            char *seg = after_redirs + 2;
            int next_op = 0;
            int next_pos = ctrl__scan_kw(seg, 0, NULL, 0, NULL, 2, &next_op);
            char *rhs = (next_pos >= 0) ? ctrl__dup_slice(seg, 0, next_pos) : strdup(seg);
            if (rhs && ((is_and && rc == 0) || (!is_and && rc != 0)))
            {
                rc = shell__exec_posix_block(rhs);
                rc = shell__normalize_exit(rc);
                shell_last_exit__ = rc;
            }
            free(rhs);
            if (has_shell_exit__ || shell_loop_ctrl__ != 0)
                break;
            if (next_pos < 0)
                break;
            after_redirs = seg + next_pos;
            continue;
        }
        break;
    }
    return rc;
}
static bool ctrl__has_top_level_newline(const char *s)
{
    int paren = 0;
    bool is_at_cmd = true;
    for (int i = 0; s[i];)
    {
        int nxt = ctrl_skip_quoted_or_subst(s, i);
        if (nxt >= 0)
        {
            i = nxt;
            is_at_cmd = false;
            continue;
        }
        char c = s[i];
        if (c == '[' && s[i + 1] == '[' && is_at_cmd && ctrl__is_kw_delim(s[i + 2]))
        {
            i += 2;
            while (s[i])
            {
                int qn = ctrl_skip_quoted_or_subst(s, i);
                if (qn >= 0)
                {
                    i = qn;
                    continue;
                }
                if (s[i] == ']' && s[i + 1] == ']' && ctrl__is_kw_delim(s[i + 2]))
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
            paren++;
            is_at_cmd = true;
        }
        else if (c == ')' && paren > 0)
        {
            paren--;
            is_at_cmd = false;
        }
        else if (c == '\n' && paren == 0)
        {
            return true;
        }
        else if (c == ';' || c == '|' || c == '&' || c == '\n')
        {
            is_at_cmd = true;
        }
        else if (c != ' ' && c != '\t')
        {
            is_at_cmd = false;
        }
        i++;
    }
    return false;
}
bool shell__try_posix_ctrl(char *input, int *out_rc)
{
    while (*input == ' ' || *input == '\t' || *input == '\n' || *input == '\r')
        input++;
    if (*input == '\0')
    {
        *out_rc = 0;
        return true;
    }
    if (ctrl__has_top_level_newline(input))
    {
        *out_rc = shell__exec_posix_block(input);
        return true;
    }
    if (input[0] == '!' && (input[1] == ' ' || input[1] == '\t'))
    {
        int rc = shell__exec_cmd(input + 2);
        *out_rc = (rc == 0) ? 1 : 0;
        shell_last_exit__ = *out_rc;
        return true;
    }
    {
        char fn_name[256];
        int bs = 0, be = 0;
        if (ctrl__parse_func_def(input, fn_name, sizeof(fn_name), &bs, &be))
        {
            ctrl__store_func(fn_name, input + bs, be - bs);
            int tail = be + 1;
            while (input[tail] == ' ' || input[tail] == '\t' || input[tail] == ';')
                tail++;
            if (input[tail] != '\0')
                *out_rc = shell__exec_posix_block(input + tail);
            else
                *out_rc = 0;
            shell_last_exit__ = shell__normalize_exit(*out_rc);
            return true;
        }
    }
    int cend = ctrl__find_compound_end(input);
    if (cend < 0)
        return false;
    *out_rc = ctrl__exec_compound_tail(input, cend);
    return true;
}
static char *ctrl__preprocess(const char *src)
{
    usize len = strlen(src);
    char *out = (char *)malloc(len + 2);
    if (!out)
        return NULL;
    usize o = 0;
    char q = 0;
    for (usize i = 0; i < len; i++)
    {
        char c = src[i];
        if (c == '\r')
            continue;
        if (q == 0 && c == '\\' && i + 1 < len && src[i + 1] == '\n')
        {
            i++;
            continue;
        }
        if (q == '"' && c == '\\' && i + 1 < len && src[i + 1] == '\n')
        {
            i++;
            continue;
        }
        if (q != '\'' && c == '\\' && i + 1 < len)
        {
            out[o++] = c;
            out[o++] = src[++i];
            continue;
        }
        if (q == 0 && c == '#' && (i == 0 || src[i - 1] == ' ' || src[i - 1] == '\t' || src[i - 1] == '\n' || src[i - 1] == ';'))
        {
            while (i < len && src[i] != '\n')
            {
                if (src[i] != '\r')
                    out[o++] = src[i];
                i++;
            }
            if (i < len)
                out[o++] = src[i];
            continue;
        }
        if (c == '\'' || c == '"')
        {
            if (q == 0)
                q = c;
            else if (q == c)
                q = 0;
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return out;
}
int shell__exec_posix_block(const char *src)
{
    if (!src || !src[0])
        return 0;
    char *pre = ctrl__preprocess(src);
    if (!pre)
    {
        fprintf(stderr, "sh: out of memory preparing script\n");
        return 1;
    }
    int saved_func_cnt = shell__func_count();
    int *hd_ids = NULL;
    int hd_cnt = 0;
    char *clean = ctrl__rewrite_heredocs(pre, &hd_ids, &hd_cnt);
    free(pre);
    if (!clean)
    {
        fprintf(stderr, "sh: failed preparing heredocs\n");
        shell__heredoc_cleanup(hd_ids, hd_cnt, false);
        return 1;
    }
    int rc = 0;
    int len = (int)strlen(clean);
    int i = 0;
    while (i < len)
    {
        while (i < len && (clean[i] == ' ' || clean[i] == '\t' || clean[i] == '\n' || clean[i] == ';'))
        {
            if (clean[i] == '\n')
                shell_lineno__++;
            i++;
        }
        if (i >= len)
            break;
        if (clean[i] == '#')
        {
            while (i < len && clean[i] != '\n')
                i++;
            continue;
        }
        int stmt_start = i;
        int stmt_lineno = shell_lineno__;
        u8 blk_stack[512];
        int blk_top = 0;
        int brace = 0;
        bool is_at_cmd = true;
        while (i < len)
        {
            int nxt = ctrl_skip_quoted_or_subst(clean, i);
            if (nxt >= 0)
            {
                i = nxt;
                is_at_cmd = false;
                continue;
            }
            char c = clean[i];
            u8 top_blk = (blk_top > 0) ? blk_stack[blk_top - 1] : 0;
            if (top_blk == 6)
            {
                if (c == ']' && clean[i + 1] == ']' && ctrl__is_kw_delim(clean[i + 2]))
                {
                    blk_top--;
                    i += 2;
                    is_at_cmd = false;
                    continue;
                }
                i++;
                continue;
            }
            if (c == '#' && (i == stmt_start || clean[i - 1] == ' ' || clean[i - 1] == '\t' || clean[i - 1] == '\n' || clean[i - 1] == ';'))
            {
                if (blk_top == 0 && brace == 0)
                {
                    int comment_pos = i;
                    while (i < len && clean[i] != '\n')
                        i++;
                    clean[comment_pos] = '\0';
                    break;
                }
                while (i < len && clean[i] != '\n')
                    i++;
                is_at_cmd = true;
                continue;
            }
            if (top_blk == 3)
            {
                if (c == ')')
                {
                    blk_stack[blk_top - 1] = 4;
                    is_at_cmd = true;
                    i++;
                    continue;
                }
                if (c == '(' || c == '|' || c == ' ' || c == '\t' || c == '\n' || c == '\r')
                {
                    if (c == '\n' || c == '(')
                        is_at_cmd = true;
                    i++;
                    continue;
                }
                if (is_at_cmd && ctrl__is_kw_at(clean, i, "esac"))
                {
                    blk_top--;
                    i += 4;
                    is_at_cmd = false;
                    continue;
                }
                is_at_cmd = false;
                i++;
                continue;
            }
            if (c == '[' && clean[i + 1] == '[' && is_at_cmd && ctrl__is_kw_delim(clean[i + 2]))
            {
                if (blk_top < 512)
                    blk_stack[blk_top++] = 6;
                is_at_cmd = false;
                i += 2;
                continue;
            }
            if (c == '(' && is_at_cmd)
            {
                if (blk_top < 512)
                    blk_stack[blk_top++] = 5;
                is_at_cmd = true;
                i++;
                continue;
            }
            if (c == '(' && !is_at_cmd)
            {
                int la = i + 1;
                while (clean[la] == ' ' || clean[la] == '\t')
                    la++;
                if (clean[la] == ')')
                {
                    i = la + 1;
                    is_at_cmd = true;
                    continue;
                }
            }
            if (c == ')' && top_blk == 5)
            {
                blk_top--;
                is_at_cmd = true;
                i++;
                continue;
            }
            if (c == '{' && is_at_cmd && ctrl__is_kw_delim(clean[i + 1]))
            {
                brace++;
                is_at_cmd = true;
                i++;
                continue;
            }
            if (c == '}' && is_at_cmd && ctrl__is_kw_delim(clean[i + 1]))
            {
                if (brace > 0)
                    brace--;
                is_at_cmd = false;
                i++;
                continue;
            }
            if (c == ';' && i + 1 < len && clean[i + 1] == ';' && top_blk == 4)
            {
                blk_stack[blk_top - 1] = 3;
                i += 2;
                is_at_cmd = true;
                continue;
            }
            if (c == '\n' && blk_top == 0 && brace == 0)
            {
                int prev = i - 1;
                while (prev >= stmt_start && (clean[prev] == ' ' || clean[prev] == '\t'))
                    prev--;
                if (prev >= stmt_start &&
                    (clean[prev] == '|' || (clean[prev] == '&' && prev > stmt_start && clean[prev - 1] == '&')))
                {
                    is_at_cmd = true;
                    i++;
                    continue;
                }
                if (ctrl__is_func_hdr_prefix(clean + stmt_start, i - stmt_start))
                {
                    int la = i + 1;
                    for (;;)
                    {
                        while (la < len && (clean[la] == ' ' || clean[la] == '\t' || clean[la] == '\n'))
                            la++;
                        if (la < len && clean[la] == '#')
                        {
                            while (la < len && clean[la] != '\n')
                                la++;
                            continue;
                        }
                        break;
                    }
                    if (la < len && clean[la] == '{' && ctrl__is_kw_delim(clean[la + 1]))
                    {
                        is_at_cmd = true;
                        i++;
                        continue;
                    }
                }
                break;
            }
            if (c == ';' || c == '\n' || c == '|' || c == '&')
            {
                is_at_cmd = true;
                i++;
                continue;
            }
            if (c == ' ' || c == '\t')
            {
                i++;
                continue;
            }
            if (top_blk == 2 && ctrl__is_kw_at(clean, i, "in"))
            {
                blk_stack[blk_top - 1] = 3;
                i += 2;
                is_at_cmd = true;
                continue;
            }
            if (is_at_cmd)
            {
                if (c == '!' && ctrl__is_kw_delim(clean[i + 1]))
                {
                    i++;
                    is_at_cmd = true;
                    continue;
                }
                if (ctrl__is_kw_at(clean, i, "if") || ctrl__is_kw_at(clean, i, "while") || ctrl__is_kw_at(clean, i, "until"))
                {
                    int klen = ctrl__is_kw_at(clean, i, "if") ? 2 : 5;
                    if (clean[i + klen] != ')')
                    {
                        if (blk_top < 512)
                            blk_stack[blk_top++] = 1;
                        i += klen;
                        is_at_cmd = true;
                        continue;
                    }
                }
                if (ctrl__is_kw_at(clean, i, "for"))
                {
                    if (clean[i + 3] != ')')
                    {
                        if (blk_top < 512)
                            blk_stack[blk_top++] = 1;
                        i += 3;
                        is_at_cmd = false;
                        continue;
                    }
                }
                if (ctrl__is_kw_at(clean, i, "case"))
                {
                    if (clean[i + 4] != ')')
                    {
                        if (blk_top < 512)
                            blk_stack[blk_top++] = 2;
                        i += 4;
                        is_at_cmd = false;
                        continue;
                    }
                }
                if (ctrl__is_kw_at(clean, i, "fi") || ctrl__is_kw_at(clean, i, "done") || ctrl__is_kw_at(clean, i, "esac"))
                {
                    int klen = ctrl__is_kw_at(clean, i, "fi") ? 2 : 4;
                    if (blk_top > 0 && blk_stack[blk_top - 1] != 5)
                        blk_top--;
                    i += klen;
                    is_at_cmd = false;
                    continue;
                }
                if (ctrl__is_kw_at(clean, i, "then") || ctrl__is_kw_at(clean, i, "else") || ctrl__is_kw_at(clean, i, "elif") || ctrl__is_kw_at(clean, i, "do"))
                {
                    while (i < len && !ctrl__is_kw_delim(clean[i]))
                        i++;
                    is_at_cmd = true;
                    continue;
                }
            }
            is_at_cmd = false;
            i++;
        }
        char *stmt = ctrl__dup_slice(clean, stmt_start, i);
        int extra_nls = 0;
        for (int k = stmt_start; k < i; k++)
        {
            if (clean[k] == '\n')
                extra_nls++;
        }
        if (i < len && clean[i] == '\n')
        {
            extra_nls++;
            i++;
        }
        shell_lineno__ = stmt_lineno;
        if (stmt && stmt[0])
        {
            char fn_name[256];
            int bs = 0, be = 0;
            if (ctrl__parse_func_def(stmt, fn_name, sizeof(fn_name), &bs, &be))
            {
                ctrl__store_func(fn_name, stmt + bs, be - bs);
                int tail = be + 1;
                while (stmt[tail] == ' ' || stmt[tail] == '\t' || stmt[tail] == ';')
                    tail++;
                rc = (stmt[tail] != '\0') ? shell__exec_posix_block(stmt + tail) : 0;
            }
            else
            {
                int cend = ctrl__find_compound_end(stmt);
                if (cend >= 0)
                    rc = ctrl__exec_compound_tail(stmt, cend);
                else
                    rc = shell__exec_cmd_single(stmt);
            }
            shell_last_exit__ = shell__normalize_exit(rc);
            rc = shell_last_exit__;
        }
        shell_lineno__ = stmt_lineno + extra_nls;
        free(stmt);
        shell__poll_signal_traps();
        if (has_shell_exit__ || shell_loop_ctrl__ != 0 || shell_func_returning__)
            break;
        if (shell_errexit__ && rc != 0)
            break;
    }
    free(clean);
    shell__heredoc_cleanup(hd_ids, hd_cnt, shell__func_count() > saved_func_cnt);
    return has_shell_exit__ ? shell_exit_code__ : rc;
}

// end