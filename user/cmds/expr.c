// expr.c
// last updated: 04/12/2026
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#define CMD_NO_FS_PROBE 1
#include "cmd_common.h"
static char **e_argv__ = NULL;
static int e_argc__ = 0;
static int e_pos__ = 0;
static bool is_int_str(const char *s, i64 *out_v)
{
    if (!s || !s[0])
        return false;
    char *end = NULL;
    i64 v = (i64)strtoll(s, &end, 10);
    if (!end || *end != '\0')
        return false;
    if (out_v)
        *out_v = v;
    return true;
}
static bool is_truthy(const char *s)
{
    if (!s || !s[0])
        return false;
    i64 v = 0;
    if (is_int_str(s, &v))
        return v != 0;
    return true;
}
static char *int_to_str(i64 v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%lld", (long long)v);
    return strdup(buf);
}
static bool bre_char_match(const char *pat, char ch, int *out_step)
{
    if (ch == '\0')
        return false;
    if (pat[0] == '.')
    {
        *out_step = 1;
        return true;
    }
    if (pat[0] == '\\' && pat[1])
    {
        *out_step = 2;
        return pat[1] == ch;
    }
    if (pat[0] == '[')
    {
        int i = 1;
        bool neg = false;
        if (pat[i] == '^')
        {
            neg = true;
            i++;
        }
        bool hit = false;
        while (pat[i] && pat[i] != ']')
        {
            if (pat[i + 1] == '-' && pat[i + 2] && pat[i + 2] != ']')
            {
                if ((unsigned char)ch >= (unsigned char)pat[i] && (unsigned char)ch <= (unsigned char)pat[i + 2])
                    hit = true;
                i += 3;
            }
            else
            {
                if (ch == pat[i])
                    hit = true;
                i++;
            }
        }
        if (pat[i] == ']')
        {
            *out_step = i + 1;
            return neg ? !hit : hit;
        }
    }
    *out_step = 1;
    return pat[0] == ch;
}
struct bre_cap
{
    const char *s_;
    const char *e_;
    bool has_grp_;
};
static const char *bre_match_here(const char *p, const char *s, struct bre_cap *cap)
{
    if (*p == '\0')
        return s;
    if (p[0] == '$' && p[1] == '\0')
        return (*s == '\0') ? s : NULL;
    if (p[0] == '\\' && p[1] == '(')
    {
        cap->has_grp_ = true;
        cap->s_ = s;
        return bre_match_here(p + 2, s, cap);
    }
    if (p[0] == '\\' && p[1] == ')')
    {
        cap->e_ = s;
        return bre_match_here(p + 2, s, cap);
    }
    int step = 1;
    if (p[0] == '\\' && p[1])
        step = 2;
    else if (p[0] == '[')
    {
        int i = 1;
        if (p[i] == '^')
            i++;
        while (p[i] && p[i] != ']')
            i++;
        if (p[i] == ']')
            step = i + 1;
    }
    if (p[step] == '*')
    {
        const char *scan = s;
        int dummy = 0;
        while (*scan && bre_char_match(p, *scan, &dummy))
            scan++;
        while (scan >= s)
        {
            struct bre_cap saved = *cap;
            const char *res = bre_match_here(p + step + 1, scan, cap);
            if (res)
                return res;
            *cap = saved;
            if (scan == s)
                break;
            scan--;
        }
        return NULL;
    }
    int dummy = 0;
    if (*s && bre_char_match(p, *s, &dummy))
        return bre_match_here(p + step, s + 1, cap);
    return NULL;
}
static char *do_match(const char *str, const char *pat)
{
    if (pat[0] == '^')
        pat++;
    struct bre_cap cap = {NULL, NULL, false};
    const char *end = bre_match_here(pat, str, &cap);
    if (!end)
    {
        bool has_grp = (strstr(pat, "\\(") != NULL);
        return strdup(has_grp ? "" : "0");
    }
    if (cap.has_grp_ && cap.s_ && cap.e_ && cap.e_ >= cap.s_)
    {
        usize len = (usize)(cap.e_ - cap.s_);
        char *out = (char *)malloc(len + 1);
        memcpy(out, cap.s_, len);
        out[len] = '\0';
        return out;
    }
    return int_to_str((i64)(end - str));
}
static char *parse_or(void);
static char *parse_primary(void)
{
    if (e_pos__ >= e_argc__)
        exit(2);
    const char *tok = e_argv__[e_pos__++];
    if (strcmp(tok, "(") == 0)
    {
        char *v = parse_or();
        if (e_pos__ >= e_argc__ || strcmp(e_argv__[e_pos__], ")") != 0)
            exit(2);
        e_pos__++;
        return v;
    }
    if (strcmp(tok, "length") == 0 && e_pos__ < e_argc__)
        return int_to_str((i64)strlen(e_argv__[e_pos__++]));
    if (strcmp(tok, "substr") == 0 && e_pos__ + 2 < e_argc__)
    {
        const char *s = e_argv__[e_pos__++];
        i64 pos = strtoll(e_argv__[e_pos__++], NULL, 10);
        i64 len = strtoll(e_argv__[e_pos__++], NULL, 10);
        i64 slen = (i64)strlen(s);
        if (pos < 1 || len <= 0 || pos > slen)
            return strdup("");
        i64 avail = slen - (pos - 1);
        if (len > avail)
            len = avail;
        char *out = (char *)malloc((usize)len + 1);
        memcpy(out, s + (pos - 1), (usize)len);
        out[len] = '\0';
        return out;
    }
    if (strcmp(tok, "index") == 0 && e_pos__ + 1 < e_argc__)
    {
        const char *s = e_argv__[e_pos__++];
        const char *chars = e_argv__[e_pos__++];
        for (i64 i = 0; s[i]; i++)
        {
            if (strchr(chars, s[i]))
                return int_to_str(i + 1);
        }
        return strdup("0");
    }
    if (strcmp(tok, "match") == 0 && e_pos__ + 1 < e_argc__)
    {
        const char *s = e_argv__[e_pos__++];
        const char *p = e_argv__[e_pos__++];
        return do_match(s, p);
    }
    return strdup(tok);
}
static char *parse_colon(void)
{
    char *l = parse_primary();
    while (e_pos__ < e_argc__ && strcmp(e_argv__[e_pos__], ":") == 0)
    {
        e_pos__++;
        char *r = parse_primary();
        char *m = do_match(l, r);
        free(l);
        free(r);
        l = m;
    }
    return l;
}
static char *parse_mul(void)
{
    char *l = parse_colon();
    while (e_pos__ < e_argc__ &&
           (strcmp(e_argv__[e_pos__], "*") == 0 || strcmp(e_argv__[e_pos__], "/") == 0 || strcmp(e_argv__[e_pos__], "%") == 0))
    {
        char op = e_argv__[e_pos__++][0];
        char *r = parse_colon();
        i64 a = 0, b = 0;
        if (!is_int_str(l, &a) || !is_int_str(r, &b))
            exit(2);
        if ((op == '/' || op == '%') && b == 0)
            exit(2);
        i64 res = (op == '*') ? (a * b) : ((op == '/') ? (a / b) : (a % b));
        free(l);
        free(r);
        l = int_to_str(res);
    }
    return l;
}
static char *parse_add(void)
{
    char *l = parse_mul();
    while (e_pos__ < e_argc__ && (strcmp(e_argv__[e_pos__], "+") == 0 || strcmp(e_argv__[e_pos__], "-") == 0))
    {
        char op = e_argv__[e_pos__++][0];
        char *r = parse_mul();
        i64 a = 0, b = 0;
        if (!is_int_str(l, &a) || !is_int_str(r, &b))
            exit(2);
        free(l);
        free(r);
        l = int_to_str((op == '+') ? (a + b) : (a - b));
    }
    return l;
}
static char *parse_rel(void)
{
    char *l = parse_add();
    while (e_pos__ < e_argc__)
    {
        const char *op = e_argv__[e_pos__];
        if (strcmp(op, "=") != 0 && strcmp(op, "!=") != 0 && strcmp(op, "<") != 0 &&
            strcmp(op, "<=") != 0 && strcmp(op, ">") != 0 && strcmp(op, ">=") != 0)
            break;
        e_pos__++;
        char *r = parse_add();
        i64 a = 0, b = 0;
        int c = (is_int_str(l, &a) && is_int_str(r, &b)) ? ((a < b) ? -1 : (a > b ? 1 : 0)) : strcmp(l, r);
        bool ok = false;
        if (strcmp(op, "=") == 0)
            ok = (c == 0);
        else if (strcmp(op, "!=") == 0)
            ok = (c != 0);
        else if (strcmp(op, "<") == 0)
            ok = (c < 0);
        else if (strcmp(op, "<=") == 0)
            ok = (c <= 0);
        else if (strcmp(op, ">") == 0)
            ok = (c > 0);
        else
            ok = (c >= 0);
        free(l);
        free(r);
        l = strdup(ok ? "1" : "0");
    }
    return l;
}
static char *parse_and(void)
{
    char *l = parse_rel();
    while (e_pos__ < e_argc__ && strcmp(e_argv__[e_pos__], "&") == 0)
    {
        e_pos__++;
        char *r = parse_rel();
        if (!is_truthy(l) || !is_truthy(r))
        {
            free(l);
            l = strdup("0");
        }
        free(r);
    }
    return l;
}
static char *parse_or(void)
{
    char *l = parse_and();
    while (e_pos__ < e_argc__ && strcmp(e_argv__[e_pos__], "|") == 0)
    {
        e_pos__++;
        char *r = parse_and();
        if (!is_truthy(l))
        {
            free(l);
            l = r;
        }
        else
            free(r);
    }
    return l;
}
int main(int argc, char **argv)
{
    int start = 1;
    if (start < argc && strcmp(argv[start], "--") == 0)
        start++;
    if (start >= argc)
    {
        cmd__usage_err("expr", "missing operand");
        return 2;
    }
    e_argv__ = argv + start;
    e_argc__ = argc - start;
    e_pos__ = 0;
    char *res = parse_or();
    if (e_pos__ != e_argc__)
    {
        free(res);
        fprintf(stderr, "expr: syntax error\n");
        return 2;
    }
    printf("%s\n", res);
    int rc = is_truthy(res) ? 0 : 1;
    free(res);
    return rc;
}

// end