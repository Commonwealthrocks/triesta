// awk.c
// last updated: 02/12/2026
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cmd_common.h"
#define AWK_MAX_RULES 64
#define AWK_MAX_VARS 2048
#define AWK_MAX_FIELDS 256
struct awk_val
{
    bool is_num_;
    double num_;
    char *str_;
};
struct awk_var
{
    char name_[64];
    char *arr_key_;
    struct awk_val val_;
    bool used_;
};
struct awk_rule
{
    int kind_;
    char *pat_;
    char *body_;
};
struct awk_vm
{
    struct awk_var vars_[AWK_MAX_VARS];
    char fs_[32];
    char ofs_[32];
    char ors_[32];
    char line_[8192];
    char *fields_[AWK_MAX_FIELDS];
    int nf_;
    int nr_;
    const char *filename_;
    bool exiting_;
    int exit_code_;
    bool next_rec_;
    bool is_loop_break_;
    bool is_loop_cont_;
};
static struct awk_val val_str(const char *s)
{
    struct awk_val v;
    v.is_num_ = false;
    v.num_ = 0.0;
    v.str_ = strdup(s ? s : "");
    return v;
}
static struct awk_val val_num(double d)
{
    struct awk_val v;
    v.is_num_ = true;
    v.num_ = d;
    char buf[64];
    long long iv = (long long)d;
    if ((double)iv == d)
        snprintf(buf, sizeof(buf), "%lld", iv);
    else
        snprintf(buf, sizeof(buf), "%.6g", d);
    v.str_ = strdup(buf);
    return v;
}
static void val_free(struct awk_val *v)
{
    free(v->str_);
    v->str_ = NULL;
}
static double val_as_num(const struct awk_val *v)
{
    if (v->is_num_)
        return v->num_;
    return (v->str_ && v->str_[0]) ? strtod(v->str_, NULL) : 0.0;
}
static const char *val_as_str(const struct awk_val *v)
{
    return v->str_ ? v->str_ : "";
}
static bool val_truthy(const struct awk_val *v)
{
    if (v->is_num_)
        return v->num_ != 0.0;
    return v->str_ && v->str_[0] != '\0' && strcmp(v->str_, "0") != 0;
}
static struct awk_var *find_var(struct awk_vm *vm, const char *name, const char *key, bool create)
{
    struct awk_var *free_slot = NULL;
    for (int i = 0; i < AWK_MAX_VARS; i++)
    {
        if (!vm->vars_[i].used_)
        {
            if (!free_slot)
                free_slot = &vm->vars_[i];
            continue;
        }
        if (strcmp(vm->vars_[i].name_, name) == 0)
        {
            if (!key && !vm->vars_[i].arr_key_)
                return &vm->vars_[i];
            if (key && vm->vars_[i].arr_key_ && strcmp(vm->vars_[i].arr_key_, key) == 0)
                return &vm->vars_[i];
        }
    }
    if (!create || !free_slot)
        return NULL;
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->used_ = true;
    snprintf(free_slot->name_, sizeof(free_slot->name_), "%s", name);
    free_slot->arr_key_ = key ? strdup(key) : NULL;
    free_slot->val_ = val_str("");
    return free_slot;
}
static struct awk_val get_var(struct awk_vm *vm, const char *name, const char *key)
{
    if (!key)
    {
        if (strcmp(name, "NR") == 0)
            return val_num((double)vm->nr_);
        if (strcmp(name, "NF") == 0)
            return val_num((double)vm->nf_);
        if (strcmp(name, "FS") == 0)
            return val_str(vm->fs_);
        if (strcmp(name, "OFS") == 0)
            return val_str(vm->ofs_);
        if (strcmp(name, "ORS") == 0)
            return val_str(vm->ors_);
        if (strcmp(name, "FILENAME") == 0)
            return val_str(vm->filename_ ? vm->filename_ : "");
    }
    struct awk_var *v = find_var(vm, name, key, false);
    if (!v)
        return val_str("");
    return v->val_.is_num_ ? val_num(v->val_.num_) : val_str(v->val_.str_);
}
static void set_var(struct awk_vm *vm, const char *name, const char *key, struct awk_val nv)
{
    if (!key)
    {
        if (strcmp(name, "FS") == 0)
        {
            snprintf(vm->fs_, sizeof(vm->fs_), "%s", val_as_str(&nv));
            val_free(&nv);
            return;
        }
        if (strcmp(name, "OFS") == 0)
        {
            snprintf(vm->ofs_, sizeof(vm->ofs_), "%s", val_as_str(&nv));
            val_free(&nv);
            return;
        }
        if (strcmp(name, "ORS") == 0)
        {
            snprintf(vm->ors_, sizeof(vm->ors_), "%s", val_as_str(&nv));
            val_free(&nv);
            return;
        }
    }
    struct awk_var *v = find_var(vm, name, key, true);
    if (!v)
    {
        val_free(&nv);
        return;
    }
    val_free(&v->val_);
    v->val_ = nv;
}
static const char *ere_match_alt(const char *p, const char *pend, const char *s);
static int ere_atom_len(const char *p, const char *pend)
{
    if (p >= pend)
        return 0;
    if (*p == '\\' && p + 1 < pend)
        return 2;
    if (*p == '[')
    {
        const char *q = p + 1;
        if (q < pend && *q == '^')
            q++;
        if (q < pend && *q == ']')
            q++;
        while (q < pend && *q != ']')
        {
            if (*q == '\\' && q + 1 < pend)
                q += 2;
            else
                q++;
        }
        if (q < pend && *q == ']')
            return (int)((q + 1) - p);
        return 1;
    }
    if (*p == '(')
    {
        int d = 1;
        const char *q = p + 1;
        while (q < pend && d > 0)
        {
            if (*q == '\\' && q + 1 < pend)
                q += 2;
            else if (*q == '[')
            {
                q++;
                if (q < pend && *q == '^')
                    q++;
                if (q < pend && *q == ']')
                    q++;
                while (q < pend && *q != ']')
                    q++;
                if (q < pend)
                    q++;
            }
            else if (*q == '(')
            {
                d++;
                q++;
            }
            else if (*q == ')')
            {
                d--;
                q++;
            }
            else
                q++;
        }
        return (int)(q - p);
    }
    return 1;
}
static bool is_ere_class_match(const char *p, int len, char ch)
{
    if (ch == '\0')
        return false;
    int i = 1;
    bool is_neg = false;
    if (i < len - 1 && p[i] == '^')
    {
        is_neg = true;
        i++;
    }
    bool is_hit = false;
    while (i < len - 1)
    {
        char c1 = p[i];
        if (c1 == '\\' && i + 1 < len - 1)
        {
            i++;
            char esc = p[i];
            c1 = (esc == 't') ? '\t' : (esc == 'n') ? '\n'
                                   : (esc == 'r')   ? '\r'
                                                    : esc;
        }
        if (i + 2 < len - 1 && p[i + 1] == '-')
        {
            int j = i + 2;
            char c2 = p[j];
            if (c2 == '\\' && j + 1 < len - 1)
            {
                j++;
                char esc = p[j];
                c2 = (esc == 't') ? '\t' : (esc == 'n') ? '\n'
                                       : (esc == 'r')   ? '\r'
                                                        : esc;
            }
            if ((u8)ch >= (u8)c1 && (u8)ch <= (u8)c2)
                is_hit = true;
            i = j + 1;
        }
        else
        {
            if (ch == c1)
                is_hit = true;
            i++;
        }
    }
    return is_neg ? !is_hit : is_hit;
}
static bool is_ere_single_match(const char *p, int len, char ch)
{
    if (ch == '\0')
        return false;
    if (len == 1 && *p == '.')
        return true;
    if (*p == '\\' && len == 2)
    {
        char c = p[1];
        if (c == 't')
            c = '\t';
        else if (c == 'n')
            c = '\n';
        else if (c == 'r')
            c = '\r';
        return ch == c;
    }
    if (*p == '[' && len >= 2 && p[len - 1] == ']')
        return is_ere_class_match(p, len, ch);
    return ch == *p;
}
static const char *ere_match_seq(const char *p, const char *pend, const char *s)
{
    if (p >= pend)
        return s;
    if (*p == '$' && p + 1 == pend)
        return (*s == '\0') ? s : NULL;
    int alen = ere_atom_len(p, pend);
    if (alen <= 0)
        return s;
    const char *after = p + alen;
    char q = (after < pend && (*after == '*' || *after == '+' || *after == '?')) ? *after : 0;
    const char *rest = q ? (after + 1) : after;
    if (*p == '(' && alen >= 2 && p[alen - 1] == ')')
    {
        const char *gstart = p + 1;
        const char *gend = p + alen - 1;
        if (!q)
        {
            const char *cur = gstart;
            while (cur <= gend)
            {
                const char *bar = cur;
                int d = 0;
                while (bar < gend)
                {
                    if (*bar == '\\' && bar + 1 < gend)
                        bar += 2;
                    else if (*bar == '[')
                    {
                        bar++;
                        if (bar < gend && *bar == '^')
                            bar++;
                        if (bar < gend && *bar == ']')
                            bar++;
                        while (bar < gend && *bar != ']')
                            bar++;
                        if (bar < gend)
                            bar++;
                    }
                    else if (*bar == '(')
                    {
                        d++;
                        bar++;
                    }
                    else if (*bar == ')')
                    {
                        d--;
                        bar++;
                    }
                    else if (*bar == '|' && d == 0)
                        break;
                    else
                        bar++;
                }
                const char *mid = ere_match_seq(cur, bar, s);
                if (mid)
                {
                    const char *fin = ere_match_seq(rest, pend, mid);
                    if (fin)
                        return fin;
                }
                if (bar >= gend)
                    break;
                cur = bar + 1;
            }
            return NULL;
        }
        if (q == '?')
        {
            const char *mid = ere_match_alt(gstart, gend, s);
            if (mid)
            {
                const char *fin = ere_match_seq(rest, pend, mid);
                if (fin)
                    return fin;
            }
            return ere_match_seq(rest, pend, s);
        }
        // '*' or '+' on a group
        const char *pos = s;
        int cnt = 0;
        const char *stack[256];
        stack[0] = s;
        while (cnt < 255)
        {
            const char *nxt = ere_match_alt(gstart, gend, pos);
            if (!nxt || nxt == pos)
                break;
            pos = nxt;
            stack[++cnt] = pos;
        }
        int min_c = (q == '+') ? 1 : 0;
        for (int k = cnt; k >= min_c; k--)
        {
            const char *fin = ere_match_seq(rest, pend, stack[k]);
            if (fin)
                return fin;
        }
        return NULL;
    }
    if (q == '*' || q == '+')
    {
        const char *scan = s;
        while (*scan && is_ere_single_match(p, alen, *scan))
            scan++;
        const char *min_s = (q == '+') ? (s + 1) : s;
        if (q == '+' && scan < min_s)
            return NULL;
        while (scan >= min_s)
        {
            const char *fin = ere_match_seq(rest, pend, scan);
            if (fin)
                return fin;
            if (scan == min_s)
                break;
            scan--;
        }
        return NULL;
    }
    if (q == '?')
    {
        if (*s && is_ere_single_match(p, alen, *s))
        {
            const char *fin = ere_match_seq(rest, pend, s + 1);
            if (fin)
                return fin;
        }
        return ere_match_seq(rest, pend, s);
    }
    if (*s && is_ere_single_match(p, alen, *s))
        return ere_match_seq(rest, pend, s + 1);
    return NULL;
}
static const char *ere_match_alt(const char *p, const char *pend, const char *s)
{
    const char *cur = p;
    while (cur <= pend)
    {
        const char *bar = cur;
        int d = 0;
        while (bar < pend)
        {
            if (*bar == '\\' && bar + 1 < pend)
                bar += 2;
            else if (*bar == '[')
            {
                bar++;
                if (bar < pend && *bar == '^')
                    bar++;
                if (bar < pend && *bar == ']')
                    bar++;
                while (bar < pend && *bar != ']')
                    bar++;
                if (bar < pend)
                    bar++;
            }
            else if (*bar == '(')
            {
                d++;
                bar++;
            }
            else if (*bar == ')')
            {
                d--;
                bar++;
            }
            else if (*bar == '|' && d == 0)
                break;
            else
                bar++;
        }
        const char *res = ere_match_seq(cur, bar, s);
        if (res)
            return res;
        if (bar >= pend)
            break;
        cur = bar + 1;
    }
    return NULL;
}
static bool regex_search(const char *pat, const char *txt)
{
    if (!pat || !txt)
        return false;
    usize plen = strlen(pat);
    if (pat[0] == '^')
        return ere_match_alt(pat + 1, pat + plen, txt) != NULL;
    for (const char *p = txt;; p++)
    {
        if (ere_match_alt(pat, pat + plen, p) != NULL)
            return true;
        if (*p == '\0')
            break;
    }
    return false;
}
static void split_fields(struct awk_vm *vm, const char *line)
{
    for (int i = 0; i < vm->nf_; i++)
    {
        free(vm->fields_[i]);
        vm->fields_[i] = NULL;
    }
    vm->nf_ = 0;
    snprintf(vm->line_, sizeof(vm->line_), "%s", line);
    const char *p = line;
    if (strcmp(vm->fs_, " ") == 0)
    {
        while (*p && vm->nf_ < AWK_MAX_FIELDS)
        {
            while (*p == ' ' || *p == '\t')
                p++;
            if (!*p)
                break;
            const char *s = p;
            while (*p && *p != ' ' && *p != '\t')
                p++;
            usize n = (usize)(p - s);
            char *f = (char *)malloc(n + 1);
            if (!f)
                break;
            memcpy(f, s, n);
            f[n] = '\0';
            vm->fields_[vm->nf_++] = f;
        }
        return;
    }
    usize fslen = strlen(vm->fs_);
    if (fslen == 0)
        return;
    while (vm->nf_ < AWK_MAX_FIELDS)
    {
        const char *m = strstr(p, vm->fs_);
        usize n = m ? (usize)(m - p) : strlen(p);
        char *f = (char *)malloc(n + 1);
        if (!f)
            break;
        memcpy(f, p, n);
        f[n] = '\0';
        vm->fields_[vm->nf_++] = f;
        if (!m)
            break;
        p = m + fslen;
    }
}
static const char *get_field(const struct awk_vm *vm, int idx)
{
    if (idx == 0)
        return vm->line_;
    if (idx >= 1 && idx <= vm->nf_)
        return vm->fields_[idx - 1];
    return "";
}
static bool is_kw_match(const char *p, const char *kw)
{
    usize klen = strlen(kw);
    return strncmp(p, kw, klen) == 0 && !isalnum((u8)p[klen]) && p[klen] != '_';
}
static void skip_horiz_ws(const char **p)
{
    for (;;)
    {
        while (**p == ' ' || **p == '\t')
            (*p)++;
        if ((*p)[0] == '\\' && (*p)[1] == '\n')
        {
            (*p) += 2;
            continue;
        }
        break;
    }
}
static void skip_ws(const char **p)
{
    for (;;)
    {
        while (**p == ' ' || **p == '\t' || **p == '\n' || **p == '\r')
            (*p)++;
        if ((*p)[0] == '\\' && (*p)[1] == '\n')
        {
            (*p) += 2;
            continue;
        }
        if (**p == '#')
        {
            while (**p && **p != '\n')
                (*p)++;
            continue;
        }
        break;
    }
}
static struct awk_val eval_expr(struct awk_vm *vm, const char **p);
static void exec_block(struct awk_vm *vm, const char **p);
static char *parse_quoted(const char **p, char q)
{
    (*p)++;
    usize cap = 128, len = 0;
    char *out = (char *)malloc(cap);
    if (!out)
        return strdup("");
    while (**p && **p != q)
    {
        char ch = *(*p)++;
        if (ch == '\\' && **p)
        {
            char esc = *(*p)++;
            if (esc == 'n')
                ch = '\n';
            else if (esc == 't')
                ch = '\t';
            else if (esc == 'r')
                ch = '\r';
            else if (q == '/' && esc != '/')
            {
                if (len + 3 >= cap)
                {
                    cap *= 2;
                    char *nb = (char *)realloc(out, cap);
                    if (!nb)
                        break;
                    out = nb;
                }
                out[len++] = '\\';
                ch = esc;
            }
            else
                ch = esc;
        }
        if (len + 2 >= cap)
        {
            cap *= 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb)
                break;
            out = nb;
        }
        out[len++] = ch;
    }
    if (**p == q)
        (*p)++;
    out[len] = '\0';
    return out;
}
static struct awk_val eval_primary(struct awk_vm *vm, const char **p)
{
    skip_ws(p);
    if (**p == '(')
    {
        (*p)++;
        struct awk_val v = eval_expr(vm, p);
        skip_ws(p);
        if (**p == ')')
            (*p)++;
        return v;
    }
    if (**p == '"' || **p == '\'')
    {
        char *s = parse_quoted(p, **p);
        struct awk_val v = val_str(s);
        free(s);
        return v;
    }
    if (**p == '/')
    {
        char *pat = parse_quoted(p, '/');
        bool m = regex_search(pat, vm->line_);
        free(pat);
        return val_num(m ? 1.0 : 0.0);
    }
    if (**p == '$')
    {
        (*p)++;
        struct awk_val iv = eval_primary(vm, p);
        int idx = (int)val_as_num(&iv);
        val_free(&iv);
        return val_str(get_field(vm, idx));
    }
    if (isdigit((unsigned char)**p) || (**p == '.' && isdigit((unsigned char)(*p)[1])))
    {
        char *end = NULL;
        double d = strtod(*p, &end);
        *p = end;
        return val_num(d);
    }
    if (isalpha((unsigned char)**p) || **p == '_')
    {
        char ident[64];
        int n = 0;
        while ((isalnum((u8)**p) || **p == '_') && n < 63)
            ident[n++] = *(*p)++;
        ident[n] = '\0';
        skip_horiz_ws(p);
        if (**p == '(')
        {
            (*p)++;
            if (strcmp(ident, "split") == 0)
            {
                struct awk_val sv = eval_expr(vm, p);
                skip_ws(p);
                if (**p == ',')
                    (*p)++;
                skip_ws(p);
                char arr_name[64];
                int an = 0;
                while ((isalnum((u8)**p) || **p == '_') && an < 63)
                    arr_name[an++] = *(*p)++;
                arr_name[an] = '\0';
                skip_ws(p);
                char sep_buf[64];
                snprintf(sep_buf, sizeof(sep_buf), "%s", vm->fs_);
                if (**p == ',')
                {
                    (*p)++;
                    struct awk_val fv = eval_expr(vm, p);
                    snprintf(sep_buf, sizeof(sep_buf), "%s", val_as_str(&fv));
                    val_free(&fv);
                }
                skip_ws(p);
                if (**p == ')')
                    (*p)++;
                for (int vi = 0; vi < AWK_MAX_VARS; vi++)
                {
                    if (vm->vars_[vi].used_ && vm->vars_[vi].arr_key_ && strcmp(vm->vars_[vi].name_, arr_name) == 0)
                    {
                        free(vm->vars_[vi].arr_key_);
                        val_free(&vm->vars_[vi].val_);
                        vm->vars_[vi].arr_key_ = NULL;
                        vm->vars_[vi].used_ = false;
                    }
                }
                const char *src = val_as_str(&sv);
                int count = 0;
                usize seplen = strlen(sep_buf);
                if (src[0] != '\0')
                {
                    if (strcmp(sep_buf, " ") == 0)
                    {
                        const char *q = src;
                        while (*q)
                        {
                            while (*q == ' ' || *q == '\t' || *q == '\n')
                                q++;
                            if (!*q)
                                break;
                            const char *st = q;
                            while (*q && *q != ' ' && *q != '\t' && *q != '\n')
                                q++;
                            char *tok = (char *)malloc((usize)(q - st) + 1);
                            if (tok)
                            {
                                memcpy(tok, st, (usize)(q - st));
                                tok[q - st] = '\0';
                                char kbuf[16];
                                snprintf(kbuf, sizeof(kbuf), "%d", ++count);
                                set_var(vm, arr_name, kbuf, val_str(tok));
                                free(tok);
                            }
                        }
                    }
                    else if (seplen > 0)
                    {
                        const char *q = src;
                        for (;;)
                        {
                            const char *m = strstr(q, sep_buf);
                            usize flen = m ? (usize)(m - q) : strlen(q);
                            char *tok = (char *)malloc(flen + 1);
                            if (tok)
                            {
                                memcpy(tok, q, flen);
                                tok[flen] = '\0';
                                char kbuf[16];
                                snprintf(kbuf, sizeof(kbuf), "%d", ++count);
                                set_var(vm, arr_name, kbuf, val_str(tok));
                                free(tok);
                            }
                            if (!m)
                                break;
                            q = m + seplen;
                        }
                    }
                }
                val_free(&sv);
                return val_num((double)count);
            }
            struct awk_val args[8];
            int nargs = 0;
            skip_ws(p);
            while (**p && **p != ')' && nargs < 8)
            {
                const char *ab = *p;
                args[nargs++] = eval_expr(vm, p);
                skip_ws(p);
                if (**p == ',')
                    (*p)++;
                skip_ws(p);
                if (*p == ab)
                    break;
            }
            if (**p == ')')
                (*p)++;
            struct awk_val res = val_str("");
            if (strcmp(ident, "length") == 0)
            {
                const char *s = nargs > 0 ? val_as_str(&args[0]) : vm->line_;
                res = val_num((double)strlen(s));
            }
            else if (strcmp(ident, "substr") == 0 && nargs >= 2)
            {
                const char *s = val_as_str(&args[0]);
                int slen = (int)strlen(s);
                int start = (int)val_as_num(&args[1]) - 1;
                if (start < 0)
                    start = 0;
                if (start > slen)
                    start = slen;
                int sublen = (nargs >= 3) ? (int)val_as_num(&args[2]) : (slen - start);
                if (sublen < 0)
                    sublen = 0;
                if (start + sublen > slen)
                    sublen = slen - start;
                char *b = (char *)malloc((usize)sublen + 1);
                if (b)
                {
                    memcpy(b, s + start, (usize)sublen);
                    b[sublen] = '\0';
                    val_free(&res);
                    res = val_str(b);
                    free(b);
                }
            }
            else if (strcmp(ident, "index") == 0 && nargs >= 2)
            {
                const char *h = val_as_str(&args[0]);
                const char *ned = val_as_str(&args[1]);
                const char *found = strstr(h, ned);
                val_free(&res);
                res = val_num(found ? (double)(found - h + 1) : 0.0);
            }
            else if (strcmp(ident, "tolower") == 0 && nargs >= 1)
            {
                char *b = strdup(val_as_str(&args[0]));
                for (int i = 0; b && b[i]; i++)
                    b[i] = (char)tolower((unsigned char)b[i]);
                val_free(&res);
                res = val_str(b ? b : "");
                free(b);
            }
            else if (strcmp(ident, "toupper") == 0 && nargs >= 1)
            {
                char *b = strdup(val_as_str(&args[0]));
                for (int i = 0; b && b[i]; i++)
                    b[i] = (char)toupper((unsigned char)b[i]);
                val_free(&res);
                res = val_str(b ? b : "");
                free(b);
            }
            else if (strcmp(ident, "int") == 0 && nargs >= 1)
            {
                val_free(&res);
                res = val_num((double)(long long)val_as_num(&args[0]));
            }
            for (int i = 0; i < nargs; i++)
                val_free(&args[i]);
            return res;
        }
        char *key = NULL;
        if (**p == '[')
        {
            (*p)++;
            struct awk_val kv = eval_expr(vm, p);
            key = strdup(val_as_str(&kv));
            val_free(&kv);
            skip_ws(p);
            if (**p == ']')
                (*p)++;
        }
        skip_horiz_ws(p);
        if ((*p)[0] == '=' && (*p)[1] != '=')
        {
            (*p)++;
            skip_ws(p);
            struct awk_val rv = eval_expr(vm, p);
            set_var(vm, ident, key, rv.is_num_ ? val_num(rv.num_) : val_str(rv.str_));
            free(key);
            return rv;
        }
        if (((*p)[0] == '+' || (*p)[0] == '-' || (*p)[0] == '*' || (*p)[0] == '/') && (*p)[1] == '=')
        {
            char op = (*p)[0];
            (*p) += 2;
            skip_ws(p);
            struct awk_val cur = get_var(vm, ident, key);
            struct awk_val rhs = eval_expr(vm, p);
            double a = val_as_num(&cur), b = val_as_num(&rhs);
            double out = (op == '+') ? (a + b) : (op == '-') ? (a - b)
                                             : (op == '*')   ? (a * b)
                                                             : (b != 0.0 ? a / b : 0.0);
            val_free(&cur);
            val_free(&rhs);
            set_var(vm, ident, key, val_num(out));
            free(key);
            return val_num(out);
        }
        if (((*p)[0] == '+' && (*p)[1] == '+') || ((*p)[0] == '-' && (*p)[1] == '-'))
        {
            double delta = ((*p)[0] == '+') ? 1.0 : -1.0;
            (*p) += 2;
            struct awk_val cur = get_var(vm, ident, key);
            double orig = val_as_num(&cur);
            val_free(&cur);
            set_var(vm, ident, key, val_num(orig + delta));
            free(key);
            return val_num(orig);
        }
        struct awk_val v = get_var(vm, ident, key);
        free(key);
        return v;
    }
    return val_str("");
}
static struct awk_val eval_unary(struct awk_vm *vm, const char **p)
{
    skip_ws(p);
    if (((*p)[0] == '+' && (*p)[1] == '+') || ((*p)[0] == '-' && (*p)[1] == '-'))
    {
        double delta = ((*p)[0] == '+') ? 1.0 : -1.0;
        (*p) += 2;
        skip_ws(p);
        char ident[64];
        int n = 0;
        while ((isalnum((u8)**p) || **p == '_') && n < 63)
            ident[n++] = *(*p)++;
        ident[n] = '\0';
        char *key = NULL;
        skip_horiz_ws(p);
        if (**p == '[')
        {
            (*p)++;
            struct awk_val kv = eval_expr(vm, p);
            key = strdup(val_as_str(&kv));
            val_free(&kv);
            skip_ws(p);
            if (**p == ']')
                (*p)++;
        }
        struct awk_val cur = get_var(vm, ident, key);
        double nv = val_as_num(&cur) + delta;
        val_free(&cur);
        set_var(vm, ident, key, val_num(nv));
        free(key);
        return val_num(nv);
    }
    if (**p == '!')
    {
        (*p)++;
        struct awk_val v = eval_unary(vm, p);
        bool b = !val_truthy(&v);
        val_free(&v);
        return val_num(b ? 1.0 : 0.0);
    }
    if (**p == '-')
    {
        (*p)++;
        struct awk_val v = eval_unary(vm, p);
        double d = -val_as_num(&v);
        val_free(&v);
        return val_num(d);
    }
    if (**p == '+')
    {
        (*p)++;
        struct awk_val v = eval_unary(vm, p);
        double d = val_as_num(&v);
        val_free(&v);
        return val_num(d);
    }
    return eval_primary(vm, p);
}
static struct awk_val eval_mul(struct awk_vm *vm, const char **p)
{
    struct awk_val v = eval_unary(vm, p);
    for (;;)
    {
        skip_horiz_ws(p);
        char op = **p;
        if (op != '*' && op != '/' && op != '%')
            break;
        (*p)++;
        skip_ws(p);
        struct awk_val r = eval_unary(vm, p);
        double a = val_as_num(&v), b = val_as_num(&r);
        val_free(&v);
        val_free(&r);
        if (op == '*')
            v = val_num(a * b);
        else if (op == '/')
            v = val_num(b != 0.0 ? a / b : 0.0);
        else
            v = val_num((long long)b != 0 ? (double)((long long)a % (long long)b) : 0.0);
    }
    return v;
}
static struct awk_val eval_add(struct awk_vm *vm, const char **p)
{
    struct awk_val v = eval_mul(vm, p);
    for (;;)
    {
        skip_horiz_ws(p);
        char op = **p;
        if (op != '+' && op != '-')
            break;
        (*p)++;
        skip_ws(p);
        struct awk_val r = eval_mul(vm, p);
        double a = val_as_num(&v), b = val_as_num(&r);
        val_free(&v);
        val_free(&r);
        v = val_num(op == '+' ? (a + b) : (a - b));
    }
    return v;
}
static struct awk_val eval_concat(struct awk_vm *vm, const char **p)
{
    struct awk_val v = eval_add(vm, p);
    for (;;)
    {
        skip_horiz_ws(p);
        char c = **p;
        if (c == '\0' || c == '\n' || c == '\r' || c == '#' || c == '{' ||
            strchr(";,)}]=<>!&|?:+-/%*", c))
            break;
        if (c == '~' || (c == '!' && (*p)[1] == '~'))
            break;
        if (is_kw_match(*p, "in") || is_kw_match(*p, "else"))
            break;
        const char *before = *p;
        struct awk_val r = eval_add(vm, p);
        if (*p == before)
        {
            val_free(&r);
            break;
        }
        const char *s1 = val_as_str(&v);
        const char *s2 = val_as_str(&r);
        char *buf = (char *)malloc(strlen(s1) + strlen(s2) + 1);
        if (buf)
        {
            strcpy(buf, s1);
            strcat(buf, s2);
        }
        val_free(&v);
        val_free(&r);
        v = val_str(buf ? buf : "");
        free(buf);
    }
    return v;
}
static struct awk_val eval_rel(struct awk_vm *vm, const char **p)
{
    struct awk_val v = eval_concat(vm, p);
    for (;;)
    {
        skip_horiz_ws(p);
        if (is_kw_match(*p, "in"))
        {
            (*p) += 2;
            skip_ws(p);
            char arr_name[64];
            int an = 0;
            while ((isalnum((u8)**p) || **p == '_') && an < 63)
                arr_name[an++] = *(*p)++;
            arr_name[an] = '\0';
            bool is_found = find_var(vm, arr_name, val_as_str(&v), false) != NULL;
            val_free(&v);
            v = val_num(is_found ? 1.0 : 0.0);
            continue;
        }
        if ((*p)[0] == '~' || ((*p)[0] == '!' && (*p)[1] == '~'))
        {
            bool neg = ((*p)[0] == '!');
            (*p) += neg ? 2 : 1;
            skip_ws(p);
            char *pat = (**p == '/') ? parse_quoted(p, '/') : NULL;
            struct awk_val pv = pat ? val_str(pat) : eval_concat(vm, p);
            free(pat);
            bool m = regex_search(val_as_str(&pv), val_as_str(&v));
            val_free(&pv);
            val_free(&v);
            v = val_num((neg ? !m : m) ? 1.0 : 0.0);
            continue;
        }
        int op = 0;
        if ((*p)[0] == '=' && (*p)[1] == '=')
            op = 1;
        else if ((*p)[0] == '!' && (*p)[1] == '=')
            op = 2;
        else if ((*p)[0] == '<' && (*p)[1] == '=')
            op = 3;
        else if ((*p)[0] == '>' && (*p)[1] == '=')
            op = 4;
        else if ((*p)[0] == '<')
            op = 5;
        else if ((*p)[0] == '>')
            op = 6;
        if (!op)
            break;
        (*p) += (op <= 4) ? 2 : 1;
        skip_ws(p);
        struct awk_val r = eval_concat(vm, p);
        int cmp;
        if (v.is_num_ && r.is_num_)
            cmp = (v.num_ < r.num_) ? -1 : (v.num_ > r.num_ ? 1 : 0);
        else
            cmp = strcmp(val_as_str(&v), val_as_str(&r));
        val_free(&v);
        val_free(&r);
        bool res = (op == 1) ? (cmp == 0) : (op == 2) ? (cmp != 0)
                                        : (op == 3)   ? (cmp <= 0)
                                        : (op == 4)   ? (cmp >= 0)
                                        : (op == 5)   ? (cmp < 0)
                                                      : (cmp > 0);
        v = val_num(res ? 1.0 : 0.0);
    }
    return v;
}
static struct awk_val eval_and(struct awk_vm *vm, const char **p)
{
    struct awk_val v = eval_rel(vm, p);
    for (;;)
    {
        skip_horiz_ws(p);
        if ((*p)[0] == '&' && (*p)[1] == '&')
        {
            (*p) += 2;
            skip_ws(p);
            struct awk_val r = eval_rel(vm, p);
            bool b = val_truthy(&v) && val_truthy(&r);
            val_free(&v);
            val_free(&r);
            v = val_num(b ? 1.0 : 0.0);
        }
        else
            break;
    }
    return v;
}
static struct awk_val eval_expr(struct awk_vm *vm, const char **p)
{
    struct awk_val v = eval_and(vm, p);
    for (;;)
    {
        skip_horiz_ws(p);
        if ((*p)[0] == '|' && (*p)[1] == '|')
        {
            (*p) += 2;
            skip_ws(p);
            struct awk_val r = eval_and(vm, p);
            bool b = val_truthy(&v) || val_truthy(&r);
            val_free(&v);
            val_free(&r);
            v = val_num(b ? 1.0 : 0.0);
        }
        else
            break;
    }
    skip_horiz_ws(p);
    if (**p == '?')
    {
        (*p)++;
        skip_ws(p);
        struct awk_val tv = eval_expr(vm, p);
        skip_ws(p);
        if (**p == ':')
        {
            (*p)++;
            skip_ws(p);
        }
        struct awk_val fv = eval_expr(vm, p);
        bool c = val_truthy(&v);
        val_free(&v);
        if (c)
        {
            val_free(&fv);
            return tv;
        }
        val_free(&tv);
        return fv;
    }
    return v;
}
static void skip_stmt_block(const char **p)
{
    skip_ws(p);
    if (**p == '{')
    {
        int d = 1;
        (*p)++;
        char q = 0;
        while (**p && d > 0)
        {
            char c = *(*p)++;
            if (q)
            {
                if (c == '\\' && **p)
                    (*p)++;
                else if (c == q)
                    q = 0;
            }
            else if (c == '#')
            {
                while (**p && **p != '\n')
                    (*p)++;
            }
            else if (c == '"' || c == '\'')
                q = c;
            else if (c == '{')
                d++;
            else if (c == '}')
                d--;
        }
        return;
    }
    char q = 0;
    while (**p && (q || (**p != ';' && **p != '\n' && **p != '}')))
    {
        char c = *(*p)++;
        if (q)
        {
            if (c == '\\' && **p)
                (*p)++;
            else if (c == q)
                q = 0;
        }
        else if (c == '#')
        {
            while (**p && **p != '\n')
                (*p)++;
        }
        else if (c == '"' || c == '\'')
            q = c;
    }
    if (**p == ';')
        (*p)++;
}
static void exec_stmt(struct awk_vm *vm, const char **p)
{
    if (vm->exiting_ || vm->next_rec_ || vm->is_loop_break_ || vm->is_loop_cont_)
        return;
    skip_ws(p);
    while (**p == ';' || **p == '#')
    {
        if (**p == '#')
            while (**p && **p != '\n')
                (*p)++;
        else
            (*p)++;
        skip_ws(p);
    }
    if (**p == '\0' || **p == '}')
        return;
    if (**p == '{')
    {
        exec_block(vm, p);
        return;
    }
    if (is_kw_match(*p, "print"))
    {
        (*p) += 5;
        while (**p == ' ' || **p == '\t')
            (*p)++;
        if (**p == '\0' || **p == ';' || **p == '\n' || **p == '}')
        {
            printf("%s%s", vm->line_, vm->ors_);
        }
        else
        {
            bool first = true;
            for (;;)
            {
                struct awk_val v = eval_expr(vm, p);
                if (!first)
                    printf("%s", vm->ofs_);
                printf("%s", val_as_str(&v));
                val_free(&v);
                first = false;
                while (**p == ' ' || **p == '\t')
                    (*p)++;
                if (**p == ',')
                {
                    (*p)++;
                    continue;
                }
                break;
            }
            printf("%s", vm->ors_);
        }
        if (**p == ';')
            (*p)++;
        return;
    }
    if (is_kw_match(*p, "printf"))
    {
        (*p) += 6;
        struct awk_val fmtv = eval_expr(vm, p);
        const char *fmt = val_as_str(&fmtv);
        struct awk_val args[8];
        int nargs = 0;
        skip_ws(p);
        while (**p == ',' && nargs < 8)
        {
            (*p)++;
            args[nargs++] = eval_expr(vm, p);
            skip_ws(p);
        }
        int ai = 0;
        for (const char *f = fmt; *f; f++)
        {
            if (*f == '%' && f[1])
            {
                if (f[1] == '%')
                {
                    putchar('%');
                    f++;
                    continue;
                }
                char spec[32];
                int sp = 0;
                spec[sp++] = *f++;
                while (*f && strchr("-+ #0123456789.*", *f) && sp < 28)
                    spec[sp++] = *f++;
                char conv = *f ? *f : 's';
                spec[sp++] = conv;
                spec[sp] = '\0';
                struct awk_val av = (ai < nargs) ? args[ai++] : val_str("");
                if (conv == 's')
                    printf(spec, val_as_str(&av));
                else if (conv == 'd' || conv == 'i' || conv == 'x' || conv == 'X' || conv == 'o')
                    printf(spec, (int)val_as_num(&av));
                else if (conv == 'c')
                    putchar((int)val_as_num(&av));
                else
                    printf(spec, val_as_num(&av));
                if (ai > nargs)
                    val_free(&av);
            }
            else
            {
                putchar(*f);
            }
        }
        for (int i = 0; i < nargs; i++)
            val_free(&args[i]);
        val_free(&fmtv);
        if (**p == ';')
            (*p)++;
        return;
    }
    if (is_kw_match(*p, "if"))
    {
        (*p) += 2;
        skip_ws(p);
        if (**p == '(')
            (*p)++;
        struct awk_val cond = eval_expr(vm, p);
        skip_ws(p);
        if (**p == ')')
            (*p)++;
        bool ok = val_truthy(&cond);
        val_free(&cond);
        if (ok)
            exec_stmt(vm, p);
        else
            skip_stmt_block(p);
        skip_ws(p);
        if (is_kw_match(*p, "else"))
        {
            (*p) += 4;
            if (!ok)
                exec_stmt(vm, p);
            else
                skip_stmt_block(p);
        }
        return;
    }
    if (is_kw_match(*p, "for"))
    {
        (*p) += 3;
        skip_ws(p);
        if (**p == '(')
            (*p)++;
        skip_ws(p);
        // check for `for (var in arr)` form before C-style `for (a; b; c)`
        const char *probe = *p;
        char iter_var[64];
        int ivn = 0;
        while ((isalnum((u8)*probe) || *probe == '_') && ivn < 63)
            iter_var[ivn++] = *probe++;
        iter_var[ivn] = '\0';
        skip_ws(&probe);
        if (ivn > 0 && is_kw_match(probe, "in"))
        {
            probe += 2;
            skip_ws(&probe);
            char arr_name[64];
            int arn = 0;
            while ((isalnum((u8)*probe) || *probe == '_') && arn < 63)
                arr_name[arn++] = *probe++;
            arr_name[arn] = '\0';
            skip_ws(&probe);
            if (*probe == ')')
                probe++;
            const char *body_p = probe;
            char **keys = (char **)malloc(AWK_MAX_VARS * sizeof(char *));
            int nkeys = 0;
            if (keys)
            {
                for (int vi = 0; vi < AWK_MAX_VARS; vi++)
                {
                    if (vm->vars_[vi].used_ && vm->vars_[vi].arr_key_ &&
                        strcmp(vm->vars_[vi].name_, arr_name) == 0)
                        keys[nkeys++] = strdup(vm->vars_[vi].arr_key_);
                }
                for (int ki = 0; ki < nkeys; ki++)
                {
                    if (vm->exiting_ || vm->next_rec_)
                        break;
                    set_var(vm, iter_var, NULL, val_str(keys[ki] ? keys[ki] : ""));
                    const char *bp = body_p;
                    exec_stmt(vm, &bp);
                    if (vm->is_loop_break_)
                    {
                        vm->is_loop_break_ = false;
                        break;
                    }
                    vm->is_loop_cont_ = false;
                }
                for (int ki = 0; ki < nkeys; ki++)
                    free(keys[ki]);
                free(keys);
            }
            *p = body_p;
            skip_stmt_block(p);
            return;
        }
        if (**p && **p != ';')
        {
            struct awk_val iv = eval_expr(vm, p);
            val_free(&iv);
        }
        skip_ws(p);
        if (**p == ';')
            (*p)++;
        skip_ws(p);
        const char *cond_p = *p;
        int pd = 0;
        while (**p && !(pd == 0 && (**p == ';' || **p == ')')))
        {
            if (**p == '(')
                pd++;
            else if (**p == ')' && pd > 0)
                pd--;
            (*p)++;
        }
        if (**p == ';')
            (*p)++;
        skip_ws(p);
        const char *step_p = *p;
        pd = 0;
        while (**p && !(pd == 0 && **p == ')'))
        {
            if (**p == '(')
                pd++;
            else if (**p == ')' && pd > 0)
                pd--;
            (*p)++;
        }
        if (**p == ')')
            (*p)++;
        const char *body_p = *p;
        for (int iter = 0; iter < 1000000; iter++)
        {
            bool is_ok = true;
            const char *cp = cond_p;
            skip_ws(&cp);
            if (*cp && *cp != ';')
            {
                struct awk_val cv = eval_expr(vm, &cp);
                is_ok = val_truthy(&cv);
                val_free(&cv);
            }
            if (!is_ok || vm->exiting_ || vm->next_rec_)
                break;
            const char *bp = body_p;
            exec_stmt(vm, &bp);
            if (vm->exiting_ || vm->next_rec_)
                break;
            if (vm->is_loop_break_)
            {
                vm->is_loop_break_ = false;
                break;
            }
            vm->is_loop_cont_ = false;
            const char *sp = step_p;
            skip_ws(&sp);
            if (*sp && *sp != ')')
            {
                struct awk_val sv = eval_expr(vm, &sp);
                val_free(&sv);
            }
        }
        *p = body_p;
        skip_stmt_block(p);
        return;
    }
    if (is_kw_match(*p, "while"))
    {
        (*p) += 5;
        skip_ws(p);
        if (**p == '(')
            (*p)++;
        const char *cond_p = *p;
        for (int iter = 0; iter < 1000000; iter++)
        {
            *p = cond_p;
            struct awk_val cond = eval_expr(vm, p);
            skip_ws(p);
            if (**p == ')')
                (*p)++;
            bool ok = val_truthy(&cond);
            val_free(&cond);
            const char *body_p = *p;
            if (!ok || vm->exiting_ || vm->next_rec_)
            {
                skip_stmt_block(p);
                break;
            }
            exec_stmt(vm, p);
            if (vm->is_loop_break_)
            {
                vm->is_loop_break_ = false;
                *p = body_p;
                skip_stmt_block(p);
                break;
            }
            vm->is_loop_cont_ = false;
        }
        return;
    }
    if (is_kw_match(*p, "break"))
    {
        (*p) += 5;
        vm->is_loop_break_ = true;
        if (**p == ';')
            (*p)++;
        return;
    }
    if (is_kw_match(*p, "continue"))
    {
        (*p) += 8;
        vm->is_loop_cont_ = true;
        if (**p == ';')
            (*p)++;
        return;
    }
    if (is_kw_match(*p, "next"))
    {
        (*p) += 4;
        vm->next_rec_ = true;
        if (**p == ';')
            (*p)++;
        return;
    }
    if (is_kw_match(*p, "exit"))
    {
        (*p) += 4;
        while (**p == ' ' || **p == '\t')
            (*p)++;
        if (**p && **p != ';' && **p != '\n' && **p != '}')
        {
            struct awk_val ev = eval_expr(vm, p);
            vm->exit_code_ = (int)val_as_num(&ev);
            val_free(&ev);
        }
        vm->exiting_ = true;
        if (**p == ';')
            (*p)++;
        return;
    }
    struct awk_val v = eval_expr(vm, p);
    val_free(&v);
    if (**p == ';')
        (*p)++;
}
static void exec_block(struct awk_vm *vm, const char **p)
{
    skip_ws(p);
    if (**p == '{')
        (*p)++;
    while (**p && **p != '}' && !vm->exiting_ && !vm->next_rec_ && !vm->is_loop_break_ && !vm->is_loop_cont_)
    {
        const char *before = *p;
        exec_stmt(vm, p);
        if (*p == before && **p && **p != '}')
            (*p)++;
        skip_ws(p);
        while (**p == ';')
        {
            (*p)++;
            skip_ws(p);
        }
    }
    if (**p == '}')
        (*p)++;
}
static int parse_program(const char *prog, struct awk_rule *rules)
{
    int nr = 0;
    const char *p = prog;
    while (*p && nr < AWK_MAX_RULES)
    {
        skip_ws(&p);
        while (*p == '#' || *p == ';')
        {
            if (*p == '#')
                while (*p && *p != '\n')
                    p++;
            else
                p++;
            skip_ws(&p);
        }
        if (!*p)
            break;
        struct awk_rule *r = &rules[nr++];
        memset(r, 0, sizeof(*r));
        if (is_kw_match(p, "BEGIN"))
        {
            r->kind_ = 1;
            p += 5;
        }
        else if (is_kw_match(p, "END"))
        {
            r->kind_ = 2;
            p += 3;
        }
        else if (*p != '{')
        {
            const char *ps = p;
            char q = 0;
            while (*p && (q || (*p != '{' && *p != '\n' && *p != ';')))
            {
                char c = *p++;
                if (q)
                {
                    if (c == '\\' && *p)
                        p++;
                    else if (c == q)
                        q = 0;
                }
                else if (c == '"' || c == '\'' || c == '/')
                    q = c;
            }
            usize plen = (usize)(p - ps);
            r->pat_ = (char *)malloc(plen + 1);
            if (r->pat_)
            {
                memcpy(r->pat_, ps, plen);
                r->pat_[plen] = '\0';
            }
        }
        skip_ws(&p);
        if (*p == '{')
        {
            const char *bs = p;
            skip_stmt_block(&p);
            usize blen = (usize)(p - bs);
            r->body_ = (char *)malloc(blen + 1);
            if (r->body_)
            {
                memcpy(r->body_, bs, blen);
                r->body_[blen] = '\0';
            }
        }
        else
        {
            r->body_ = strdup("{ print }");
        }
    }
    return nr;
}
static void run_rules_pass(struct awk_vm *vm, struct awk_rule *rules, int nrules, int kind)
{
    for (int i = 0; i < nrules && !vm->exiting_ && !vm->next_rec_; i++)
    {
        if (rules[i].kind_ != kind)
            continue;
        if (kind == 0 && rules[i].pat_ && rules[i].pat_[0])
        {
            const char *pp = rules[i].pat_;
            struct awk_val pv = eval_expr(vm, &pp);
            bool ok = val_truthy(&pv);
            val_free(&pv);
            if (!ok)
                continue;
        }
        const char *bp = rules[i].body_;
        exec_block(vm, &bp);
    }
}
int main(int argc, char **argv)
{
    struct awk_vm *vm = (struct awk_vm *)calloc(1, sizeof(struct awk_vm));
    if (!vm)
        return 1;
    strcpy(vm->fs_, " ");
    strcpy(vm->ofs_, " ");
    strcpy(vm->ors_, "\n");
    char *prog_text = NULL;
    int argi = 1;
    for (; argi < argc; argi++)
    {
        const char *a = argv[argi];
        if (strcmp(a, "-F") == 0 && argi + 1 < argc)
        {
            snprintf(vm->fs_, sizeof(vm->fs_), "%s", argv[++argi]);
        }
        else if (strncmp(a, "-F", 2) == 0)
        {
            snprintf(vm->fs_, sizeof(vm->fs_), "%s", a + 2);
        }
        else if (strcmp(a, "-v") == 0 && argi + 1 < argc)
        {
            const char *kv = argv[++argi];
            const char *eq = strchr(kv, '=');
            if (eq)
            {
                char vn[64];
                usize l = (usize)(eq - kv);
                if (l >= sizeof(vn))
                    l = sizeof(vn) - 1;
                memcpy(vn, kv, l);
                vn[l] = '\0';
                set_var(vm, vn, NULL, val_str(eq + 1));
            }
        }
        else if (strcmp(a, "-f") == 0 && argi + 1 < argc)
        {
            FILE *fp = fopen(argv[++argi], "r");
            if (!fp)
            {
                free(vm);
                return 1;
            }
            fseek(fp, 0, SEEK_END);
            long sz = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            if (sz < 0)
                sz = 0;
            prog_text = (char *)malloc((usize)sz + 1);
            if (prog_text)
            {
                usize nr = fread(prog_text, 1, (usize)sz, fp);
                prog_text[nr] = '\0';
            }
            fclose(fp);
        }
        else
            break;
    }
    if (!prog_text)
    {
        if (argi >= argc)
        {
            free(vm);
            return 1;
        }
        prog_text = strdup(argv[argi++]);
    }
    struct awk_rule rules[AWK_MAX_RULES];
    int nrules = parse_program(prog_text ? prog_text : "", rules);
    run_rules_pass(vm, rules, nrules, 1);
    bool need_records = false;
    for (int i = 0; i < nrules; i++)
        if (rules[i].kind_ == 0 || rules[i].kind_ == 2)
            need_records = true;
    if (need_records && !vm->exiting_)
    {
        int nfiles = argc - argi;
        for (int f = 0; f < (nfiles > 0 ? nfiles : 1) && !vm->exiting_; f++)
        {
            const char *fname = (nfiles > 0) ? argv[argi + f] : "-";
            FILE *in = (strcmp(fname, "-") == 0) ? stdin : fopen(fname, "r");
            if (!in)
                continue;
            vm->filename_ = fname;
            char line[8192];
            while (fgets(line, (int)sizeof(line), in) && !vm->exiting_)
            {
                usize len = strlen(line);
                while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                    line[--len] = '\0';
                vm->nr_++;
                vm->next_rec_ = false;
                split_fields(vm, line);
                run_rules_pass(vm, rules, nrules, 0);
            }
            if (in != stdin)
                fclose(in);
        }
    }
    vm->exiting_ = false;
    run_rules_pass(vm, rules, nrules, 2);
    int rc = vm->exit_code_;
    for (int i = 0; i < nrules; i++)
    {
        free(rules[i].pat_);
        free(rules[i].body_);
    }
    for (int i = 0; i < vm->nf_; i++)
        free(vm->fields_[i]);
    for (int i = 0; i < AWK_MAX_VARS; i++)
        if (vm->vars_[i].used_)
        {
            free(vm->vars_[i].arr_key_);
            val_free(&vm->vars_[i].val_);
        }
    free(prog_text);
    free(vm);
    return rc;
}

// end