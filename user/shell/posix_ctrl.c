// posix_ctrl.c
// last updated: 02/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
bool shell_posix_mode__ = false;
bool shell_errexit__ = false;
int shell_loop_ctrl__ = 0;
bool shell_func_returning__ = false;
int shell_func_retcode__ = 0;
const char *shell_arg0__ = "shell";
char **shell_pos_argv__ = NULL;
int shell_pos_argc__ = 0;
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
struct arith_ctx
{
    const char *p_;
};
static void arith__skip(struct arith_ctx *c)
{
    while (*c->p_ == ' ' || *c->p_ == '\t' || *c->p_ == '\n' || *c->p_ == '\r')
        c->p_++;
}
static i64 arith__parse_ternary(struct arith_ctx *c);
static i64 arith__parse_primary(struct arith_ctx *c)
{
    arith__skip(c);
    if (*c->p_ == '(')
    {
        c->p_++;
        i64 v = arith__parse_ternary(c);
        arith__skip(c);
        if (*c->p_ == ')')
            c->p_++;
        return v;
    }
    if (isdigit((unsigned char)*c->p_))
    {
        char *end = NULL;
        i64 v = (i64)strtoll(c->p_, &end, 0);
        if (end && end > c->p_)
            c->p_ = end;
        return v;
    }
    if (*c->p_ == '$')
        c->p_++;
    if (isalpha((unsigned char)*c->p_) || *c->p_ == '_')
    {
        char name[64];
        int n = 0;
        while ((isalnum((unsigned char)*c->p_) || *c->p_ == '_') && n < 63)
            name[n++] = *c->p_++;
        name[n] = '\0';
        const char *val = getenv(name);
        return (val && val[0]) ? (i64)strtoll(val, NULL, 0) : 0;
    }
    if (isdigit((unsigned char)*c->p_))
    {
        int idx = *c->p_++ - '0';
        if (idx >= 1 && idx <= shell_pos_argc__ && shell_pos_argv__)
            return (i64)strtoll(shell_pos_argv__[idx - 1], NULL, 0);
        return 0;
    }
    return 0;
}
static i64 arith__parse_unary(struct arith_ctx *c)
{
    arith__skip(c);
    if (*c->p_ == '+')
    {
        c->p_++;
        return arith__parse_unary(c);
    }
    if (*c->p_ == '-')
    {
        c->p_++;
        return -arith__parse_unary(c);
    }
    if (*c->p_ == '!')
    {
        c->p_++;
        return !arith__parse_unary(c);
    }
    if (*c->p_ == '~')
    {
        c->p_++;
        return ~arith__parse_unary(c);
    }
    return arith__parse_primary(c);
}
static i64 arith__parse_mul(struct arith_ctx *c)
{
    i64 v = arith__parse_unary(c);
    for (;;)
    {
        arith__skip(c);
        char op = *c->p_;
        if (op != '*' && op != '/' && op != '%')
            break;
        c->p_++;
        i64 r = arith__parse_unary(c);
        if (op == '*')
            v *= r;
        else if (op == '/')
            v = (r != 0) ? (v / r) : 0;
        else
            v = (r != 0) ? (v % r) : 0;
    }
    return v;
}
static i64 arith__parse_add(struct arith_ctx *c)
{
    i64 v = arith__parse_mul(c);
    for (;;)
    {
        arith__skip(c);
        char op = *c->p_;
        if (op != '+' && op != '-')
            break;
        c->p_++;
        i64 r = arith__parse_mul(c);
        v = (op == '+') ? (v + r) : (v - r);
    }
    return v;
}
static i64 arith__parse_shift(struct arith_ctx *c)
{
    i64 v = arith__parse_add(c);
    for (;;)
    {
        arith__skip(c);
        if (c->p_[0] == '<' && c->p_[1] == '<')
        {
            c->p_ += 2;
            v <<= arith__parse_add(c);
        }
        else if (c->p_[0] == '>' && c->p_[1] == '>')
        {
            c->p_ += 2;
            v >>= arith__parse_add(c);
        }
        else
            break;
    }
    return v;
}
static i64 arith__parse_rel(struct arith_ctx *c)
{
    i64 v = arith__parse_shift(c);
    for (;;)
    {
        arith__skip(c);
        if (c->p_[0] == '<' && c->p_[1] == '=')
        {
            c->p_ += 2;
            v = (v <= arith__parse_shift(c));
        }
        else if (c->p_[0] == '>' && c->p_[1] == '=')
        {
            c->p_ += 2;
            v = (v >= arith__parse_shift(c));
        }
        else if (c->p_[0] == '<' && c->p_[1] != '<')
        {
            c->p_++;
            v = (v < arith__parse_shift(c));
        }
        else if (c->p_[0] == '>' && c->p_[1] != '>')
        {
            c->p_++;
            v = (v > arith__parse_shift(c));
        }
        else
            break;
    }
    return v;
}
static i64 arith__parse_eq(struct arith_ctx *c)
{
    i64 v = arith__parse_rel(c);
    for (;;)
    {
        arith__skip(c);
        if (c->p_[0] == '=' && c->p_[1] == '=')
        {
            c->p_ += 2;
            v = (v == arith__parse_rel(c));
        }
        else if (c->p_[0] == '!' && c->p_[1] == '=')
        {
            c->p_ += 2;
            v = (v != arith__parse_rel(c));
        }
        else
            break;
    }
    return v;
}
static i64 arith__parse_bitand(struct arith_ctx *c)
{
    i64 v = arith__parse_eq(c);
    for (;;)
    {
        arith__skip(c);
        if (c->p_[0] == '&' && c->p_[1] != '&')
        {
            c->p_++;
            v &= arith__parse_eq(c);
        }
        else
            break;
    }
    return v;
}
static i64 arith__parse_bitxor(struct arith_ctx *c)
{
    i64 v = arith__parse_bitand(c);
    for (;;)
    {
        arith__skip(c);
        if (*c->p_ == '^')
        {
            c->p_++;
            v ^= arith__parse_bitand(c);
        }
        else
            break;
    }
    return v;
}
static i64 arith__parse_bitor(struct arith_ctx *c)
{
    i64 v = arith__parse_bitxor(c);
    for (;;)
    {
        arith__skip(c);
        if (c->p_[0] == '|' && c->p_[1] != '|')
        {
            c->p_++;
            v |= arith__parse_bitxor(c);
        }
        else
            break;
    }
    return v;
}
static i64 arith__parse_land(struct arith_ctx *c)
{
    i64 v = arith__parse_bitor(c);
    for (;;)
    {
        arith__skip(c);
        if (c->p_[0] == '&' && c->p_[1] == '&')
        {
            c->p_ += 2;
            i64 r = arith__parse_bitor(c);
            v = (v != 0 && r != 0);
        }
        else
            break;
    }
    return v;
}
static i64 arith__parse_lor(struct arith_ctx *c)
{
    i64 v = arith__parse_land(c);
    for (;;)
    {
        arith__skip(c);
        if (c->p_[0] == '|' && c->p_[1] == '|')
        {
            c->p_ += 2;
            i64 r = arith__parse_land(c);
            v = (v != 0 || r != 0);
        }
        else
            break;
    }
    return v;
}
static i64 arith__parse_ternary(struct arith_ctx *c)
{
    i64 v = arith__parse_lor(c);
    arith__skip(c);
    if (*c->p_ == '?')
    {
        c->p_++;
        i64 t = arith__parse_ternary(c);
        arith__skip(c);
        if (*c->p_ == ':')
            c->p_++;
        i64 f = arith__parse_ternary(c);
        return v ? t : f;
    }
    return v;
}
i64 shell__eval_arith(const char *expr)
{
    if (!expr)
        return 0;
    struct arith_ctx c;
    c.p_ = expr;
    return arith__parse_ternary(&c);
}
static bool is_kw_delim(char c)
{
    return c == '\0' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ';' || c == '&' || c == '|' || c == '(' || c == ')';
}
static bool is_kw_at(const char *s, int pos, const char *kw)
{
    usize klen = strlen(kw);
    if (pos > 0 && !is_kw_delim(s[pos - 1]))
        return false;
    if (strncmp(s + pos, kw, klen) != 0)
        return false;
    return is_kw_delim(s[pos + (int)klen]);
}
static char *ctrl__dup_slice(const char *s, int start, int end)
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
// scan forward from pos to find matching keyword at nesting depth 0
static int ctrl__find_kw(const char *s, int pos, const char *const *targets, int ntargets, int *out_which)
{
    char q = 0;
    int paren = 0;
    int depth = 0;
    int brace = 0;
    bool at_cmd_start = true;
    for (int i = pos; s[i]; i++)
    {
        char c = s[i];
        if (q == 0 && c == '\\' && s[i + 1])
        {
            i++;
            at_cmd_start = false;
            continue;
        }
        if (q == '"' && c == '\\' && (s[i + 1] == '"' || s[i + 1] == '\\' || s[i + 1] == '$' || s[i + 1] == '`'))
        {
            i++;
            continue;
        }
        if (c == '\'' || c == '"')
        {
            if (q == 0)
                q = c;
            else if (q == c)
                q = 0;
            at_cmd_start = false;
            continue;
        }
        if (q != 0)
            continue;
        if (c == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\n' || s[i - 1] == ';'))
        {
            while (s[i] && s[i] != '\n')
                i++;
            at_cmd_start = true;
            continue;
        }
        if (c == '(')
        {
            paren++;
            at_cmd_start = true;
            continue;
        }
        if (c == ')')
        {
            if (paren > 0)
                paren--;
            continue;
        }
        if (paren > 0)
            continue;
        if (c == '{' && at_cmd_start && is_kw_delim(s[i + 1]))
        {
            brace++;
            at_cmd_start = true;
            continue;
        }
        if (c == '}' && at_cmd_start && is_kw_delim(s[i + 1]))
        {
            if (depth == 0 && brace == 0)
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
            continue;
        }
        if (c == ';' || c == '\n' || c == '|' || c == '&')
        {
            at_cmd_start = true;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r')
            continue;
        if (at_cmd_start)
        {
            if (depth == 0 && brace == 0)
            {
                for (int t = 0; t < ntargets; t++)
                {
                    if (is_kw_at(s, i, targets[t]))
                    {
                        if (out_which)
                            *out_which = t;
                        return i;
                    }
                }
            }
            if (is_kw_at(s, i, "if") || is_kw_at(s, i, "for") || is_kw_at(s, i, "while") || is_kw_at(s, i, "until") || is_kw_at(s, i, "case"))
            {
                depth++;
                while (s[i + 1] && !is_kw_delim(s[i + 1]))
                    i++;
                at_cmd_start = false;
                continue;
            }
            if (is_kw_at(s, i, "fi") || is_kw_at(s, i, "done") || is_kw_at(s, i, "esac"))
            {
                if (depth > 0)
                    depth--;
                while (s[i + 1] && !is_kw_delim(s[i + 1]))
                    i++;
                at_cmd_start = false;
                continue;
            }
            if (is_kw_at(s, i, "then") || is_kw_at(s, i, "else") || is_kw_at(s, i, "elif") || is_kw_at(s, i, "do"))
            {
                while (s[i + 1] && !is_kw_delim(s[i + 1]))
                    i++;
                at_cmd_start = true;
                continue;
            }
        }
        at_cmd_start = false;
    }
    return -1;
}
static int ctrl__exec_if(const char *s)
{
    int pos = 2;
    for (;;)
    {
        static const char *const k_then[] = {"then"};
        int then_pos = ctrl__find_kw(s, pos, k_then, 1, NULL);
        if (then_pos < 0)
        {
            fprintf(stderr, "sh: syntax error: expected 'then'\n");
            return 2;
        }
        char *cond = ctrl__dup_slice(s, pos, then_pos);
        static const char *const k_branch[] = {"elif", "else", "fi"};
        int which = -1;
        int br_pos = ctrl__find_kw(s, then_pos + 4, k_branch, 3, &which);
        if (br_pos < 0)
        {
            free(cond);
            fprintf(stderr, "sh: syntax error: expected 'fi'\n");
            return 2;
        }
        bool saved_err = shell_errexit__;
        shell_errexit__ = false;
        int cond_rc = cond ? shell__exec_posix_block(cond) : 1;
        shell_errexit__ = saved_err;
        free(cond);
        if (has_shell_exit__)
            return shell_exit_code__;
        if (cond_rc == 0)
        {
            char *body = ctrl__dup_slice(s, then_pos + 4, br_pos);
            int rc = body ? shell__exec_posix_block(body) : 0;
            free(body);
            return rc;
        }
        if (which == 0)
        {
            pos = br_pos + 4;
            continue;
        }
        if (which == 1)
        {
            static const char *const k_fi[] = {"fi"};
            int fi_pos = ctrl__find_kw(s, br_pos + 4, k_fi, 1, NULL);
            if (fi_pos < 0)
            {
                fprintf(stderr, "sh: syntax error: expected 'fi'\n");
                return 2;
            }
            char *ebody = ctrl__dup_slice(s, br_pos + 4, fi_pos);
            int rc = ebody ? shell__exec_posix_block(ebody) : 0;
            free(ebody);
            return rc;
        }
        return 0;
    }
}
static int ctrl__exec_for(const char *s)
{
    int pos = 3;
    while (s[pos] == ' ' || s[pos] == '\t')
        pos++;
    char varname[64];
    int vn = 0;
    while (s[pos] && !is_kw_delim(s[pos]) && vn < 63)
        varname[vn++] = s[pos++];
    varname[vn] = '\0';
    if (vn == 0)
        return 2;
    static const char *const k_do[] = {"do"};
    int do_pos = ctrl__find_kw(s, pos, k_do, 1, NULL);
    if (do_pos < 0)
    {
        fprintf(stderr, "sh: syntax error: expected 'do'\n");
        return 2;
    }
    static const char *const k_done[] = {"done"};
    int done_pos = ctrl__find_kw(s, do_pos + 2, k_done, 1, NULL);
    if (done_pos < 0)
    {
        fprintf(stderr, "sh: syntax error: expected 'done'\n");
        return 2;
    }
    char *hdr = ctrl__dup_slice(s, pos, do_pos);
    char *body = ctrl__dup_slice(s, do_pos + 2, done_pos);
    char *items_buf = (char *)malloc(SHELL_LINE_MAX);
    char *items_exp = (char *)malloc(SHELL_LINE_MAX);
    char *items_glob = (char *)malloc(SHELL_LINE_MAX);
    char *arg_store = (char *)malloc(SHELL_LINE_MAX);
    char **items = (char **)malloc(512 * sizeof(char *));
    if (!hdr || !body || !items_buf || !items_exp || !items_glob || !arg_store || !items)
    {
        free(hdr);
        free(body);
        free(items_buf);
        free(items_exp);
        free(items_glob);
        free(arg_store);
        free(items);
        return 1;
    }
    int nitems = 0;
    if (hdr[0] == '\0')
    {
        for (int i = 0; i < shell_pos_argc__ && nitems < 511; i++)
            items[nitems++] = shell_pos_argv__[i];
    }
    else
    {
        char *p = hdr;
        if (strncmp(p, "in", 2) == 0 && (p[2] == '\0' || p[2] == ' ' || p[2] == '\t' || p[2] == '\n'))
        {
            p += 2;
            while (*p == ' ' || *p == '\t' || *p == '\n')
                p++;
            shell__expand_cmdsub(p, items_buf, SHELL_LINE_MAX);
            shell__expand_vars(items_buf, items_exp, SHELL_LINE_MAX);
            shell__expand_globs(items_exp, items_glob, SHELL_LINE_MAX);
            nitems = shell__split_argv(items_glob, arg_store, SHELL_LINE_MAX, items, 512);
        }
    }
    int rc = 0;
    for (int i = 0; i < nitems; i++)
    {
        setenv(varname, items[i], 1);
        rc = shell__exec_posix_block(body);
        if (has_shell_exit__)
            break;
        if (shell_loop_ctrl__ == 1)
        {
            shell_loop_ctrl__ = 0;
            break;
        }
        if (shell_loop_ctrl__ == 2)
        {
            shell_loop_ctrl__ = 0;
            continue;
        }
    }
    free(hdr);
    free(body);
    free(items_buf);
    free(items_exp);
    free(items_glob);
    free(arg_store);
    free(items);
    return rc;
}
static int ctrl__exec_while(const char *s, bool is_until)
{
    int pos = is_until ? 5 : 5;
    static const char *const k_do[] = {"do"};
    int do_pos = ctrl__find_kw(s, pos, k_do, 1, NULL);
    if (do_pos < 0)
    {
        fprintf(stderr, "sh: syntax error: expected 'do'\n");
        return 2;
    }
    static const char *const k_done[] = {"done"};
    int done_pos = ctrl__find_kw(s, do_pos + 2, k_done, 1, NULL);
    if (done_pos < 0)
    {
        fprintf(stderr, "sh: syntax error: expected 'done'\n");
        return 2;
    }
    char *cond = ctrl__dup_slice(s, pos, do_pos);
    char *body = ctrl__dup_slice(s, do_pos + 2, done_pos);
    int rc = 0;
    for (;;)
    {
        bool saved_err = shell_errexit__;
        shell_errexit__ = false;
        int crc = cond ? shell__exec_posix_block(cond) : 1;
        shell_errexit__ = saved_err;
        if (has_shell_exit__)
            break;
        bool go = is_until ? (crc != 0) : (crc == 0);
        if (!go)
            break;
        rc = body ? shell__exec_posix_block(body) : 0;
        if (has_shell_exit__)
            break;
        if (shell_loop_ctrl__ == 1)
        {
            shell_loop_ctrl__ = 0;
            break;
        }
        if (shell_loop_ctrl__ == 2)
        {
            shell_loop_ctrl__ = 0;
            continue;
        }
    }
    free(cond);
    free(body);
    return rc;
}
static int ctrl__exec_case(const char *s)
{
    int pos = 4;
    while (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n')
        pos++;
    int word_start = pos;
    char wq = 0;
    while (s[pos])
    {
        if (wq == 0 && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n'))
            break;
        if (s[pos] == '\\' && s[pos + 1] && wq != '\'')
        {
            pos += 2;
            continue;
        }
        if (s[pos] == '\'' || s[pos] == '"')
        {
            if (wq == 0)
                wq = s[pos];
            else if (wq == s[pos])
                wq = 0;
        }
        pos++;
    }
    int word_end = pos;
    while (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n')
        pos++;
    if (!is_kw_at(s, pos, "in"))
        return 2;
    int in_pos = pos;
    static const char *const k_esac[] = {"esac"};
    int esac_pos = ctrl__find_kw(s, in_pos + 2, k_esac, 1, NULL);
    if (esac_pos < 0)
        return 2;
    char *word_raw = ctrl__dup_slice(s, word_start, word_end);
    char word_cmd[1024];
    char word_exp[1024];
    char word_store[1024];
    char *wargv[4];
    shell__expand_cmdsub(word_raw ? word_raw : "", word_cmd, (int)sizeof(word_cmd));
    shell__expand_vars(word_cmd, word_exp, (int)sizeof(word_exp));
    int wargc = shell__split_argv(word_exp, word_store, sizeof(word_store), wargv, 4);
    const char *word = (wargc > 0) ? wargv[0] : "";
    free(word_raw);
    int cur = in_pos + 2;
    while (cur < esac_pos)
    {
        while (cur < esac_pos && (s[cur] == ' ' || s[cur] == '\t' || s[cur] == '\n' || s[cur] == '\r' || s[cur] == ';'))
            cur++;
        if (cur >= esac_pos)
            break;
        if (s[cur] == '(')
            cur++;
        int pat_start = cur;
        char q = 0;
        while (cur < esac_pos)
        {
            if (q == 0 && s[cur] == ')')
                break;
            if (s[cur] == '\\' && cur + 1 < esac_pos && q != '\'')
            {
                cur += 2;
                continue;
            }
            if (s[cur] == '\'' || s[cur] == '"')
            {
                if (q == 0)
                    q = s[cur];
                else if (q == s[cur])
                    q = 0;
            }
            cur++;
        }
        if (cur >= esac_pos)
            break;
        int pat_end = cur;
        cur++;
        int body_start = cur;
        int depth = 0;
        q = 0;
        while (cur < esac_pos)
        {
            if (q == 0 && depth == 0 && s[cur] == ';' && s[cur + 1] == ';')
                break;
            if (s[cur] == '\\' && cur + 1 < esac_pos && q != '\'')
            {
                cur += 2;
                continue;
            }
            if (s[cur] == '\'' || s[cur] == '"')
            {
                if (q == 0)
                    q = s[cur];
                else if (q == s[cur])
                    q = 0;
            }
            else if (q == 0)
            {
                if (is_kw_at(s, cur, "case"))
                    depth++;
                else if (is_kw_at(s, cur, "esac") && depth > 0)
                    depth--;
            }
            cur++;
        }
        int body_end = cur;
        if (cur + 1 < esac_pos && s[cur] == ';' && s[cur + 1] == ';')
            cur += 2;
        char *pats = ctrl__dup_slice(s, pat_start, pat_end);
        bool matched = false;
        if (pats)
        {
            char *p = pats;
            while (*p)
            {
                char *bar = strchr(p, '|');
                if (bar)
                    *bar = '\0';
                char pexp[512];
                char pstore[512];
                char *pargv[4];
                shell__expand_vars(p, pexp, (int)sizeof(pexp));
                int pargc = shell__split_argv(pexp, pstore, sizeof(pstore), pargv, 4);
                const char *pat = (pargc > 0) ? pargv[0] : "";
                if (is_glob_match(pat, word))
                {
                    matched = true;
                    break;
                }
                if (!bar)
                    break;
                p = bar + 1;
            }
            free(pats);
        }
        if (matched)
        {
            char *body = ctrl__dup_slice(s, body_start, body_end);
            int rc = body ? shell__exec_posix_block(body) : 0;
            free(body);
            return rc;
        }
    }
    return 0;
}
#define SHELL_MAX_FUNCS 64
struct shell_func_ent
{
    char name_[64];
    char *body_;
};
static struct shell_func_ent shell_funcs__[SHELL_MAX_FUNCS];
static int shell_func_cnt__ = 0;
static bool is_ident_char(char c, bool first)
{
    return first ? (isalpha((unsigned char)c) || c == '_') : (isalnum((unsigned char)c) || c == '_');
}
static bool ctrl__parse_func_def(const char *s, char *out_name, usize name_cap, int *out_body_start, int *out_body_end)
{
    int i = 0;
    while (s[i] == ' ' || s[i] == '\t')
        i++;
    if (strncmp(s + i, "function", 8) == 0 && (s[i + 8] == ' ' || s[i + 8] == '\t'))
    {
        i += 8;
        while (s[i] == ' ' || s[i] == '\t')
            i++;
    }
    if (!is_ident_char(s[i], true))
        return false;
    int ns = i;
    while (is_ident_char(s[i], false))
        i++;
    int nlen = i - ns;
    if (nlen <= 0 || (usize)nlen >= name_cap)
        return false;
    while (s[i] == ' ' || s[i] == '\t')
        i++;
    if (s[i] == '(')
    {
        i++;
        while (s[i] == ' ' || s[i] == '\t')
            i++;
        if (s[i] != ')')
            return false;
        i++;
    }
    else if (strncmp(s, "function", 8) != 0)
    {
        return false;
    }
    while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n')
        i++;
    if (s[i] != '{')
        return false;
    int brace_open = i;
    i++;
    int depth = 1;
    char q = 0;
    while (s[i] && depth > 0)
    {
        char c = s[i++];
        if (q)
        {
            if (c == '\\' && s[i])
                i++;
            else if (c == q)
                q = 0;
        }
        else if (c == '\'' || c == '"')
            q = c;
        else if (c == '{')
            depth++;
        else if (c == '}')
            depth--;
    }
    if (depth != 0)
        return false;
    memcpy(out_name, s + ns, (usize)nlen);
    out_name[nlen] = '\0';
    *out_body_start = brace_open + 1;
    *out_body_end = i - 1;
    return true;
}
static void ctrl__store_func(const char *name, const char *body, int len)
{
    for (int i = 0; i < shell_func_cnt__; i++)
    {
        if (strcmp(shell_funcs__[i].name_, name) == 0)
        {
            free(shell_funcs__[i].body_);
            shell_funcs__[i].body_ = ctrl__dup_slice(body, 0, len);
            return;
        }
    }
    if (shell_func_cnt__ < SHELL_MAX_FUNCS)
    {
        snprintf(shell_funcs__[shell_func_cnt__].name_, sizeof(shell_funcs__[0].name_), "%s", name);
        shell_funcs__[shell_func_cnt__].body_ = ctrl__dup_slice(body, 0, len);
        shell_func_cnt__++;
    }
}
bool shell__is_func_defined(const char *name)
{
    if (!name || !name[0])
        return false;
    for (int i = 0; i < shell_func_cnt__; i++)
    {
        if (strcmp(shell_funcs__[i].name_, name) == 0)
            return true;
    }
    return false;
}
bool shell__try_call_func(const char *cmd, int argc, char **argv, int *out_rc)
{
    if (!cmd || !cmd[0])
        return false;
    for (int i = 0; i < shell_func_cnt__; i++)
    {
        if (strcmp(shell_funcs__[i].name_, cmd) == 0)
        {
            char **saved_argv = shell_pos_argv__;
            int saved_argc = shell_pos_argc__;
            bool saved_ret = shell_func_returning__;
            int saved_code = shell_func_retcode__;
            shell_pos_argv__ = (argc > 1) ? &argv[1] : NULL;
            shell_pos_argc__ = (argc > 1) ? (argc - 1) : 0;
            shell_func_returning__ = false;
            shell_func_retcode__ = 0;
            int rc = shell__exec_posix_block(shell_funcs__[i].body_ ? shell_funcs__[i].body_ : "");
            if (shell_func_returning__)
                rc = shell_func_retcode__;
            shell_pos_argv__ = saved_argv;
            shell_pos_argc__ = saved_argc;
            shell_func_returning__ = saved_ret;
            shell_func_retcode__ = saved_code;
            *out_rc = rc;
            return true;
        }
    }
    return false;
}
static char *ctrl__rewrite_heredocs(const char *src, char hd_paths[][64], int *out_hd_cnt, int max_hd)
{
    *out_hd_cnt = 0;
    usize len = strlen(src);
    usize cap = len + 1024;
    char *out = (char *)malloc(cap);
    if (!out)
        return NULL;
    usize o = 0;
    usize i = 0;
    while (i < len)
    {
        usize line_start = i;
        while (i < len && src[i] != '\n')
            i++;
        usize line_end = i;
        if (i < len && src[i] == '\n')
            i++;
        usize hd_pos = (usize)-1;
        char q = 0;
        for (usize k = line_start; k + 1 < line_end; k++)
        {
            char c = src[k];
            if (q)
            {
                if (c == '\\' && k + 1 < line_end)
                    k++;
                else if (c == q)
                    q = 0;
                continue;
            }
            if (c == '\'' || c == '"')
            {
                q = c;
                continue;
            }
            if (c == '\\' && k + 1 < line_end)
            {
                k++;
                continue;
            }
            if (c == '#')
                break;
            if (c == '<' && src[k + 1] == '<' && (k + 2 >= line_end || src[k + 2] != '<'))
            {
                hd_pos = k;
                break;
            }
        }
        if (hd_pos == (usize)-1 || *out_hd_cnt >= max_hd)
        {
            usize chunk = line_end - line_start + (line_end < len ? 1U : 0U);
            if (o + chunk + 1 >= cap)
            {
                cap = (o + chunk + 1024) * 2;
                char *nb = (char *)realloc(out, cap);
                if (!nb)
                    break;
                out = nb;
            }
            memcpy(out + o, src + line_start, line_end - line_start);
            o += line_end - line_start;
            if (line_end < len)
                out[o++] = '\n';
            continue;
        }
        usize p = hd_pos + 2;
        bool strip_tabs = false;
        if (p < line_end && src[p] == '-')
        {
            strip_tabs = true;
            p++;
        }
        while (p < line_end && (src[p] == ' ' || src[p] == '\t'))
            p++;
        char delim[128];
        int dlen = 0;
        bool quoted_delim = false;
        char dq = 0;
        while (p < line_end && dlen < 127)
        {
            char c = src[p];
            if (!dq && (c == ' ' || c == '\t' || c == ';' || c == '|' || c == '&' || c == '>' || c == '<'))
                break;
            p++;
            if (c == '\'' || c == '"')
            {
                quoted_delim = true;
                if (!dq)
                    dq = c;
                else if (dq == c)
                    dq = 0;
                continue;
            }
            if (c == '\\' && p < line_end)
            {
                quoted_delim = true;
                delim[dlen++] = src[p++];
                continue;
            }
            delim[dlen++] = c;
        }
        delim[dlen] = '\0';
        char tmp_path[64];
        snprintf(tmp_path, sizeof(tmp_path), "/tmp/shhdXXXXXX");
        int hfd = mkstemp(tmp_path);
        if (hfd >= 0)
        {
            while (i < len)
            {
                usize bls = i;
                while (i < len && src[i] != '\n')
                    i++;
                usize ble = i;
                if (i < len && src[i] == '\n')
                    i++;
                usize chk_s = bls;
                if (strip_tabs)
                    while (chk_s < ble && src[chk_s] == '\t')
                        chk_s++;
                if ((int)(ble - chk_s) == dlen && dlen > 0 && strncmp(src + chk_s, delim, (usize)dlen) == 0)
                    break;
                usize raw_len = ble - chk_s;
                char *raw_line = (char *)malloc(raw_len + 1);
                if (raw_line)
                {
                    memcpy(raw_line, src + chk_s, raw_len);
                    raw_line[raw_len] = '\0';
                    if (!quoted_delim && strchr(raw_line, '$'))
                    {
                        char *exp_line = (char *)malloc(SHELL_LINE_MAX);
                        if (exp_line)
                        {
                            shell__expand_vars(raw_line, exp_line, SHELL_LINE_MAX);
                            write(hfd, exp_line, strlen(exp_line));
                            free(exp_line);
                        }
                        else
                            write(hfd, raw_line, raw_len);
                    }
                    else
                    {
                        write(hfd, raw_line, raw_len);
                    }
                    write(hfd, "\n", 1);
                    free(raw_line);
                }
            }
            close(hfd);
            snprintf(hd_paths[*out_hd_cnt], 64, "%s", tmp_path);
            (*out_hd_cnt)++;
        }
        char rep[96];
        int rlen = snprintf(rep, sizeof(rep), " < %s ", tmp_path);
        usize need = (hd_pos - line_start) + (usize)rlen + (line_end - p) + 2;
        if (o + need >= cap)
        {
            cap = (o + need + 1024) * 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb)
                break;
            out = nb;
        }
        memcpy(out + o, src + line_start, hd_pos - line_start);
        o += hd_pos - line_start;
        memcpy(out + o, rep, (usize)rlen);
        o += (usize)rlen;
        memcpy(out + o, src + p, line_end - p);
        o += line_end - p;
        if (line_end < len)
            out[o++] = '\n';
    }
    out[o] = '\0';
    return out;
}
static int ctrl__find_compound_end(const char *s)
{
    if (is_kw_at(s, 0, "if"))
    {
        static const char *const k[] = {"fi"};
        int p = ctrl__find_kw(s, 2, k, 1, NULL);
        return (p >= 0) ? (p + 2) : -1;
    }
    if (is_kw_at(s, 0, "for"))
    {
        static const char *const k[] = {"done"};
        int p = ctrl__find_kw(s, 3, k, 1, NULL);
        return (p >= 0) ? (p + 4) : -1;
    }
    if (is_kw_at(s, 0, "while") || is_kw_at(s, 0, "until"))
    {
        static const char *const k[] = {"done"};
        int p = ctrl__find_kw(s, 5, k, 1, NULL);
        return (p >= 0) ? (p + 4) : -1;
    }
    if (is_kw_at(s, 0, "case"))
    {
        static const char *const k[] = {"esac"};
        int p = ctrl__find_kw(s, 4, k, 1, NULL);
        return (p >= 0) ? (p + 4) : -1;
    }
    if (s[0] == '{' && is_kw_delim(s[1]))
    {
        static const char *const k[] = {"}"};
        int p = ctrl__find_kw(s, 1, k, 1, NULL);
        return (p >= 0) ? (p + 1) : -1;
    }
    return -1;
}
static int ctrl__exec_compound_tail(char *input, int cend)
{
    int tail = cend;
    while (input[tail] == ' ' || input[tail] == '\t')
        tail++;
    int saved_fds[16];
    int target_fds[16];
    int redir_cnt = 0;
    char *after_redirs = input + tail;
    if (input[tail] != '\0' && input[tail] != ';' &&
        !(input[tail] == '&' && input[tail + 1] == '&') &&
        !(input[tail] == '|' && input[tail + 1] == '|'))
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
    int rc = 0;
    if (is_kw_at(head, 0, "if"))
        rc = ctrl__exec_if(head);
    else if (is_kw_at(head, 0, "for"))
        rc = ctrl__exec_for(head);
    else if (is_kw_at(head, 0, "while"))
        rc = ctrl__exec_while(head, false);
    else if (is_kw_at(head, 0, "until"))
        rc = ctrl__exec_while(head, true);
    else if (is_kw_at(head, 0, "case"))
        rc = ctrl__exec_case(head);
    else if (head[0] == '{')
    {
        int hlen = (int)strlen(head);
        char *inner = ctrl__dup_slice(head, 1, hlen - 1);
        rc = inner ? shell__exec_posix_block(inner) : 0;
        free(inner);
    }
    free(head);
    shell__restore_tail_redirs(saved_fds, target_fds, redir_cnt);
    rc = shell__normalize_exit(rc);
    shell_last_exit__ = rc;
    if (has_shell_exit__ || shell_loop_ctrl__ != 0)
        return rc;
    while (*after_redirs == ' ' || *after_redirs == '\t')
        after_redirs++;
    if (after_redirs[0] == ';')
    {
        if (after_redirs[1])
            rc = shell__exec_posix_block(after_redirs + 1);
    }
    else if (after_redirs[0] == '&' && after_redirs[1] == '&')
    {
        if (rc == 0)
            rc = shell__exec_posix_block(after_redirs + 2);
    }
    else if (after_redirs[0] == '|' && after_redirs[1] == '|')
    {
        if (rc != 0)
            rc = shell__exec_posix_block(after_redirs + 2);
    }
    return rc;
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
    if (strchr(input, '\n') != NULL)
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
        char fn_name[64];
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
        return 1;
    char hd_paths[16][64];
    int hd_cnt = 0;
    char *clean = ctrl__rewrite_heredocs(pre, hd_paths, &hd_cnt, 16);
    free(pre);
    if (!clean)
    {
        for (int h = 0; h < hd_cnt; h++)
            unlink(hd_paths[h]);
        return 1;
    }
    int rc = 0;
    int len = (int)strlen(clean);
    int i = 0;
    while (i < len)
    {
        while (i < len && (clean[i] == ' ' || clean[i] == '\t' || clean[i] == '\n' || clean[i] == ';'))
            i++;
        if (i >= len)
            break;
        if (clean[i] == '#')
        {
            while (i < len && clean[i] != '\n')
                i++;
            continue;
        }
        if (!shell_posix_mode__ && (strncmp(clean + i, "REM ", 4) == 0 || strncmp(clean + i, "rem ", 4) == 0))
        {
            while (i < len && clean[i] != '\n')
                i++;
            continue;
        }
        int stmt_start = i;
        char q = 0;
        int paren = 0;
        int depth = 0;
        int brace = 0;
        bool at_cmd = true;
        while (i < len)
        {
            char c = clean[i];
            if (q == 0 && c == '\\' && i + 1 < len)
            {
                i += 2;
                at_cmd = false;
                continue;
            }
            if (q == '"' && c == '\\' && i + 1 < len && (clean[i + 1] == '"' || clean[i + 1] == '\\' || clean[i + 1] == '$' || clean[i + 1] == '`'))
            {
                i += 2;
                continue;
            }
            if (c == '\'' || c == '"')
            {
                if (q == 0)
                    q = c;
                else if (q == c)
                    q = 0;
                at_cmd = false;
                i++;
                continue;
            }
            if (q != 0)
            {
                i++;
                continue;
            }
            if (c == '#' && (i == stmt_start || clean[i - 1] == ' ' || clean[i - 1] == '\t' || clean[i - 1] == '\n' || clean[i - 1] == ';'))
            {
                if (depth == 0 && brace == 0 && paren == 0)
                {
                    int comment_pos = i;
                    while (i < len && clean[i] != '\n')
                        i++;
                    clean[comment_pos] = '\0';
                    break;
                }
                while (i < len && clean[i] != '\n')
                    i++;
                at_cmd = true;
                continue;
            }
            if (c == '(')
            {
                paren++;
                at_cmd = true;
                i++;
                continue;
            }
            if (c == ')')
            {
                if (paren > 0)
                    paren--;
                i++;
                continue;
            }
            if (paren > 0)
            {
                i++;
                continue;
            }
            if (c == '{' && at_cmd && is_kw_delim(clean[i + 1]))
            {
                brace++;
                at_cmd = true;
                i++;
                continue;
            }
            if (c == '}' && at_cmd && is_kw_delim(clean[i + 1]))
            {
                if (brace > 0)
                    brace--;
                at_cmd = false;
                i++;
                continue;
            }
            if (c == '\n' && depth == 0 && brace == 0)
            {
                break;
            }
            if (c == ';' || c == '\n' || c == '|' || c == '&')
            {
                at_cmd = true;
                i++;
                continue;
            }
            if (c == ' ' || c == '\t')
            {
                i++;
                continue;
            }
            if (at_cmd)
            {
                if (is_kw_at(clean, i, "if") || is_kw_at(clean, i, "for") || is_kw_at(clean, i, "while") || is_kw_at(clean, i, "until") || is_kw_at(clean, i, "case"))
                {
                    depth++;
                    while (i < len && !is_kw_delim(clean[i]))
                        i++;
                    at_cmd = false;
                    continue;
                }
                if (is_kw_at(clean, i, "fi") || is_kw_at(clean, i, "done") || is_kw_at(clean, i, "esac"))
                {
                    if (depth > 0)
                        depth--;
                    while (i < len && !is_kw_delim(clean[i]))
                        i++;
                    at_cmd = false;
                    continue;
                }
                if (is_kw_at(clean, i, "then") || is_kw_at(clean, i, "else") || is_kw_at(clean, i, "elif") || is_kw_at(clean, i, "do"))
                {
                    while (i < len && !is_kw_delim(clean[i]))
                        i++;
                    at_cmd = true;
                    continue;
                }
            }
            at_cmd = false;
            i++;
        }
        char *stmt = ctrl__dup_slice(clean, stmt_start, i);
        if (i < len && clean[i] == '\n')
            i++;
        if (stmt && stmt[0])
        {
            char fn_name[64];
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
                    rc = shell__exec_cmd(stmt);
            }
            shell_last_exit__ = shell__normalize_exit(rc);
            rc = shell_last_exit__;
        }
        free(stmt);
        shell__poll_signal_traps();
        if (has_shell_exit__ || shell_loop_ctrl__ != 0 || shell_func_returning__)
            break;
        if (shell_errexit__ && rc != 0)
            break;
    }
    free(clean);
    for (int h = 0; h < hd_cnt; h++)
        unlink(hd_paths[h]);
    return has_shell_exit__ ? shell_exit_code__ : rc;
}

// end