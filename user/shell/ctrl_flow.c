// ctrl_flow.c
// last updated: 26/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
int ctrl__exec_if(const char *s)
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
        bool was_errexit = shell_errexit__;
        shell_errexit__ = false;
        int cond_rc = cond ? shell__exec_posix_block(cond) : 1;
        shell_errexit__ = was_errexit;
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
static bool ctrl__is_ifs_ws(char c, const char *ifs)
{
    return (c == ' ' || c == '\t' || c == '\n') && (strchr(ifs, c) != NULL);
}
int shell__split_ifs(const char *input, char *out_buf, usize cap, char **out_argv, int max_args)
{
    const char *ifs = getenv("IFS");
    if (!ifs)
        ifs = " \t\n";
    int argc = 0;
    usize spos = 0;
    const char *p = input ? input : "";
    while (*p && argc < max_args - 1)
    {
        while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || ctrl__is_ifs_ws(*p, ifs)))
            p++;
        if (!*p)
            break;
        out_argv[argc++] = out_buf + spos;
        char q = 0;
        bool is_nonws_delim = false;
        while (*p)
        {
            if (*p == SHELL_CTL_ESC && p[1])
            {
                p++;
                if (spos + 1 < cap)
                    out_buf[spos++] = *p;
                p++;
                continue;
            }
            if (q == 0)
            {
                if (*p == '"' || *p == '\'')
                {
                    q = *p++;
                    continue;
                }
                if (*p == '\\' && is_shell_escape_char(p[1]))
                {
                    p++;
                    if (spos + 1 < cap)
                        out_buf[spos++] = *p;
                    p++;
                    continue;
                }
                if (*p == ' ' || *p == '\t' || *p == '\n')
                    break;
                if (*p == SHELL_CTL_DELIM || (ifs[0] && strchr(ifs, *p) != NULL))
                {
                    is_nonws_delim = true;
                    break;
                }
            }
            else if (q == '"' && *p == '\\' && (p[1] == '"' || p[1] == '\\' || p[1] == '$' || p[1] == '`'))
            {
                p++;
                if (spos + 1 < cap)
                    out_buf[spos++] = *p;
                p++;
                continue;
            }
            else if (*p == q)
            {
                q = 0;
                p++;
                continue;
            }
            if (spos + 1 < cap)
                out_buf[spos++] = *p;
            p++;
        }
        if (spos < cap)
            out_buf[spos++] = '\0';
        else
            out_buf[cap - 1] = '\0';
        if (is_nonws_delim)
        {
            p++;
            while (*p && ctrl__is_ifs_ws(*p, ifs))
                p++;
        }
        else
        {
            bool has_ifs_ws = false;
            while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || ctrl__is_ifs_ws(*p, ifs)))
            {
                if (ctrl__is_ifs_ws(*p, ifs))
                    has_ifs_ws = true;
                p++;
            }
            if (has_ifs_ws && *p == SHELL_CTL_DELIM)
            {
                p++;
                while (*p && ctrl__is_ifs_ws(*p, ifs))
                    p++;
            }
        }
    }
    out_argv[argc] = NULL;
    return argc;
}
int ctrl__exec_for(const char *s)
{
    int pos = 3;
    while (s[pos] == ' ' || s[pos] == '\t')
        pos++;
    char varname[SHELL_VARNAME_MAX];
    int vn = 0;
    while (s[pos] && !ctrl__is_kw_delim(s[pos]) && vn < SHELL_VARNAME_MAX - 1)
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
    char **items = (char **)malloc(SHELL_MAX_ARGS * sizeof(char *));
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
        usize spos = 0;
        for (int i = 0; i < shell_pos_argc__ && nitems < SHELL_MAX_ARGS - 1; i++)
        {
            const char *src_a = shell_pos_argv__[i] ? shell_pos_argv__[i] : "";
            usize al = strlen(src_a);
            if (spos + al + 1 >= SHELL_LINE_MAX)
                break;
            memcpy(arg_store + spos, src_a, al + 1);
            items[nitems++] = arg_store + spos;
            spos += al + 1;
        }
    }
    else
    {
        char *p = hdr;
        while (*p == ' ' || *p == '\t' || *p == '\n')
            p++;
        int hlen = (int)strlen(p);
        while (hlen > 0 && (p[hlen - 1] == ' ' || p[hlen - 1] == '\t' || p[hlen - 1] == '\n' || p[hlen - 1] == ';'))
            p[--hlen] = '\0';
        if (strncmp(p, "in", 2) == 0 && (p[2] == '\0' || p[2] == ' ' || p[2] == '\t' || p[2] == '\n'))
        {
            p += 2;
            while (*p == ' ' || *p == '\t' || *p == '\n')
                p++;
            shell__expand_braces(p, items_buf, SHELL_LINE_MAX);
            shell__expand_vars(items_buf, items_exp, SHELL_LINE_MAX);
            shell__expand_globs(items_exp, items_glob, SHELL_LINE_MAX);
            nitems = shell__split_ifs(items_glob, arg_store, SHELL_LINE_MAX, items, SHELL_MAX_ARGS);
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
int ctrl__exec_while(const char *s, bool is_until)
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
        bool was_errexit = shell_errexit__;
        shell_errexit__ = false;
        int crc = cond ? shell__exec_posix_block(cond) : 1;
        shell_errexit__ = was_errexit;
        if (has_shell_exit__)
            break;
        bool is_go = is_until ? (crc != 0) : (crc == 0);
        if (!is_go)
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
int ctrl__exec_case(const char *s)
{
    int pos = 4;
    while (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n')
        pos++;
    int word_start = pos;
    char wq = 0;
    bool is_wbt = false;
    int wparen = 0;
    while (s[pos])
    {
        if (wq == 0 && !is_wbt && wparen == 0 && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n'))
            break;
        if (s[pos] == '\\' && s[pos + 1] && wq != '\'')
        {
            pos += 2;
            continue;
        }
        if (wq != '\'' && s[pos] == '`')
        {
            is_wbt = !is_wbt;
            pos++;
            continue;
        }
        if (is_wbt)
        {
            pos++;
            continue;
        }
        if (s[pos] == '\'' || s[pos] == '"')
        {
            if (wq == 0)
                wq = s[pos];
            else if (wq == s[pos])
                wq = 0;
        }
        else if (wq != '\'')
        {
            if (s[pos] == '$' && s[pos + 1] == '(')
                wparen++;
            else if (s[pos] == '(' && wparen > 0)
                wparen++;
            else if (s[pos] == ')' && wparen > 0)
                wparen--;
        }
        pos++;
    }
    int word_end = pos;
    while (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n')
        pos++;
    if (!ctrl__is_kw_at(s, pos, "in"))
        return 2;
    int in_pos = pos;
    static const char *const k_esac[] = {"esac"};
    int esac_pos = ctrl__find_kw(s, in_pos + 2, k_esac, 1, NULL);
    if (esac_pos < 0)
        return 2;
    char *word_raw = ctrl__dup_slice(s, word_start, word_end);
    char *word = (char *)malloc(SHELL_LINE_MAX);
    if (!word)
    {
        free(word_raw);
        return 1;
    }
    shell__expand_word(word_raw ? word_raw : "", word, SHELL_LINE_MAX);
    free(word_raw);
    int cur = in_pos + 2;
    while (cur < esac_pos)
    {
        while (cur < esac_pos && (s[cur] == ' ' || s[cur] == '\t' || s[cur] == '\n' || s[cur] == '\r' || s[cur] == ';'))
            cur++;
        if (cur < esac_pos && s[cur] == '#')
        {
            while (cur < esac_pos && s[cur] != '\n')
                cur++;
            continue;
        }
        if (cur >= esac_pos)
            break;
        if (s[cur] == '(')
            cur++;
        int pat_start = cur;
        char q = 0;
        bool is_pat_br = false;
        while (cur < esac_pos)
        {
            if (q == 0 && !is_pat_br && s[cur] == ')')
                break;
            if (s[cur] == '\\' && cur + 1 < esac_pos && q != '\'')
            {
                cur += 2;
                continue;
            }
            if (q == 0)
            {
                if (!is_pat_br && s[cur] == '[')
                {
                    is_pat_br = true;
                    cur++;
                    if (cur < esac_pos && (s[cur] == '!' || s[cur] == '^'))
                        cur++;
                    if (cur < esac_pos && s[cur] == ']')
                        cur++;
                    continue;
                }
                if (is_pat_br && s[cur] == ']')
                {
                    is_pat_br = false;
                    cur++;
                    continue;
                }
            }
            if (!is_pat_br && (s[cur] == '\'' || s[cur] == '"'))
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
        bool is_body_bt = false;
        bool is_body_cmd = true;
        while (cur < esac_pos)
        {
            if (q == 0 && !is_body_bt && depth == 0 && s[cur] == ';' && s[cur + 1] == ';')
                break;
            if (s[cur] == '\\' && cur + 1 < esac_pos && q != '\'')
            {
                cur += 2;
                is_body_cmd = false;
                continue;
            }
            if (q != '\'' && s[cur] == '`')
            {
                is_body_bt = !is_body_bt;
                cur++;
                is_body_cmd = false;
                continue;
            }
            if (is_body_bt)
            {
                cur++;
                continue;
            }
            if (s[cur] == '\'' || s[cur] == '"')
            {
                if (q == 0)
                    q = s[cur];
                else if (q == s[cur])
                    q = 0;
                is_body_cmd = false;
            }
            else if (q == 0)
            {
                if (s[cur] == '#' &&
                    (cur == body_start || s[cur - 1] == ' ' || s[cur - 1] == '\t' || s[cur - 1] == '\n' ||
                     s[cur - 1] == ';'))
                {
                    while (cur < esac_pos && s[cur] != '\n')
                        cur++;
                    is_body_cmd = true;
                    continue;
                }
                if (s[cur] == ';' || s[cur] == '\n' || s[cur] == '|' || s[cur] == '&' || s[cur] == '{' ||
                    s[cur] == '(' || s[cur] == ')')
                {
                    is_body_cmd = true;
                }
                else if (s[cur] != ' ' && s[cur] != '\t' && s[cur] != '\r')
                {
                    if (is_body_cmd)
                    {
                        if (ctrl__is_kw_at(s, cur, "case") && s[cur + 4] != ')')
                        {
                            depth++;
                            cur += 4;
                            is_body_cmd = false;
                            continue;
                        }
                        if (ctrl__is_kw_at(s, cur, "esac") && s[cur + 4] != ')' && depth > 0)
                        {
                            depth--;
                            cur += 4;
                            is_body_cmd = false;
                            continue;
                        }
                        if (ctrl__is_kw_at(s, cur, "then") || ctrl__is_kw_at(s, cur, "else") || ctrl__is_kw_at(s, cur, "elif") ||
                            ctrl__is_kw_at(s, cur, "do") || ctrl__is_kw_at(s, cur, "if") || ctrl__is_kw_at(s, cur, "while") ||
                            ctrl__is_kw_at(s, cur, "until"))
                        {
                            while (cur < esac_pos && !ctrl__is_kw_delim(s[cur]))
                                cur++;
                            is_body_cmd = true;
                            continue;
                        }
                    }
                    is_body_cmd = false;
                }
            }
            cur++;
        }
        int body_end = cur;
        if (cur + 1 < esac_pos && s[cur] == ';' && s[cur + 1] == ';')
            cur += 2;
        char *pats = ctrl__dup_slice(s, pat_start, pat_end);
        bool is_matched = false;
        if (pats)
        {
            char *p = pats;
            while (*p)
            {
                char *bar = NULL;
                char pq = 0;
                bool is_pbr = false;
                for (char *sc = p; *sc; sc++)
                {
                    if (*sc == '\\' && sc[1] && pq != '\'')
                    {
                        sc++;
                        continue;
                    }
                    if (pq == 0)
                    {
                        if (!is_pbr && *sc == '[')
                        {
                            is_pbr = true;
                            if (sc[1] == '!' || sc[1] == '^')
                                sc++;
                            if (sc[1] == ']')
                                sc++;
                            continue;
                        }
                        if (is_pbr && *sc == ']')
                        {
                            is_pbr = false;
                            continue;
                        }
                        if (!is_pbr && *sc == '|')
                        {
                            bar = sc;
                            break;
                        }
                    }
                    if (!is_pbr && (*sc == '\'' || *sc == '"'))
                    {
                        if (pq == 0)
                            pq = *sc;
                        else if (pq == *sc)
                            pq = 0;
                    }
                }
                if (bar)
                    *bar = '\0';
                char *ps = p;
                while (*ps == ' ' || *ps == '\t' || *ps == '\n' || *ps == '\r')
                    ps++;
                usize plen = strlen(ps);
                while (plen > 0 && (ps[plen - 1] == ' ' || ps[plen - 1] == '\t' || ps[plen - 1] == '\n' || ps[plen - 1] == '\r'))
                {
                    if (plen >= 2 && ps[plen - 2] == '\\')
                        break;
                    ps[--plen] = '\0';
                }
                char pat[4096];
                shell__expand_word(ps, pat, (int)sizeof(pat));
                if (is_glob_match(pat, word))
                {
                    is_matched = true;
                    break;
                }
                if (!bar)
                    break;
                p = bar + 1;
            }
            free(pats);
        }
        if (is_matched)
        {
            char *body = ctrl__dup_slice(s, body_start, body_end);
            int rc = body ? shell__exec_posix_block(body) : 0;
            free(body);
            free(word);
            return rc;
        }
    }
    free(word);
    return 0;
}

// end