// awk.c
// last updated: 26/12/2026
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cmd_common.h"
#define AWK_MAX_RULES 512
#define AWK_VAR_INIT_BUCKETS 4096
#define AWK_MAX_FIELDS 4096
#define AWK_MAX_FUNCS 256
#define AWK_MAX_FUNC_PARAMS 64
#define AWK_MAX_IO 256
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
    struct awk_var *next_;
};
struct awk_rule
{
    int kind_;
    char *pat_;
    char *body_;
};
struct awk_func
{
    char name_[64];
    char params_[AWK_MAX_FUNC_PARAMS][64];
    int nparams_;
    char *body_;
};
struct awk_io
{
    bool is_used_;
    bool is_pipe_;
    bool is_write_;
    char *path_;
    FILE *fp_;
};
struct awk_vm
{
    struct awk_var **var_buckets_;
    usize var_nbuckets_;
    usize var_cnt_;
    struct awk_func funcs_[AWK_MAX_FUNCS];
    int nfuncs_;
    struct awk_io ios_[AWK_MAX_IO];
    FILE *cur_in_;
    char fs_[128];
    char ofs_[128];
    char ors_[128];
    char *line_;
    usize line_cap_;
    char *fields_[AWK_MAX_FIELDS];
    int nf_;
    int nr_;
    const char *filename_;
    bool exiting_;
    int exit_code_;
    bool next_rec_;
    bool is_loop_break_;
    bool is_loop_cont_;
    bool is_returning_;
    struct awk_val ret_val_;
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
static u32 awk_var_hash(const char *name, const char *key)
{
    u32 h = 2166136261U;
    for (const u8 *p = (const u8 *)name; *p; p++)
    {
        h ^= *p;
        h *= 16777619U;
    }
    if (key)
    {
        h ^= 0xFFU;
        h *= 16777619U;
        for (const u8 *p = (const u8 *)key; *p; p++)
        {
            h ^= *p;
            h *= 16777619U;
        }
    }
    return h;
}
static int awk_var_grow(struct awk_vm *vm)
{
    usize new_n = vm->var_nbuckets_ ? (vm->var_nbuckets_ * 2) : AWK_VAR_INIT_BUCKETS;
    struct awk_var **nb = (struct awk_var **)calloc(new_n, sizeof(struct awk_var *));
    if (!nb)
        return -1;
    usize mask = new_n - 1;
    for (usize i = 0; i < vm->var_nbuckets_; i++)
    {
        struct awk_var *v = vm->var_buckets_[i];
        while (v)
        {
            struct awk_var *nxt = v->next_;
            usize idx = (usize)awk_var_hash(v->name_, v->arr_key_) & mask;
            v->next_ = nb[idx];
            nb[idx] = v;
            v = nxt;
        }
    }
    free(vm->var_buckets_);
    vm->var_buckets_ = nb;
    vm->var_nbuckets_ = new_n;
    return 0;
}
static struct awk_var *awk_var_slot(struct awk_vm *vm, const char *name, const char *key, bool should_create)
{
    if (vm->var_nbuckets_ > 0)
    {
        usize idx = (usize)awk_var_hash(name, key) & (vm->var_nbuckets_ - 1);
        for (struct awk_var *v = vm->var_buckets_[idx]; v; v = v->next_)
        {
            if (strcmp(v->name_, name) == 0)
            {
                if (!key && !v->arr_key_)
                    return v;
                if (key && v->arr_key_ && strcmp(v->arr_key_, key) == 0)
                    return v;
            }
        }
    }
    if (!should_create)
        return NULL;
    if (vm->var_nbuckets_ == 0 || (vm->var_cnt_ + 1) * 2 > vm->var_nbuckets_)
    {
        if (awk_var_grow(vm) != 0)
            return NULL;
    }
    struct awk_var *nv = (struct awk_var *)calloc(1, sizeof(*nv));
    if (!nv)
        return NULL;
    snprintf(nv->name_, sizeof(nv->name_), "%s", name);
    nv->arr_key_ = key ? strdup(key) : NULL;
    nv->val_ = val_str("");
    usize idx = (usize)awk_var_hash(nv->name_, nv->arr_key_) & (vm->var_nbuckets_ - 1);
    nv->next_ = vm->var_buckets_[idx];
    vm->var_buckets_[idx] = nv;
    vm->var_cnt_++;
    return nv;
}
static void awk_var_unlink(struct awk_vm *vm, const char *name, const char *key)
{
    if (vm->var_nbuckets_ == 0)
        return;
    usize idx = (usize)awk_var_hash(name, key) & (vm->var_nbuckets_ - 1);
    struct awk_var **pp = &vm->var_buckets_[idx];
    while (*pp)
    {
        struct awk_var *v = *pp;
        bool is_match = (strcmp(v->name_, name) == 0) &&
                        ((!key && !v->arr_key_) || (key && v->arr_key_ && strcmp(v->arr_key_, key) == 0));
        if (is_match)
        {
            *pp = v->next_;
            free(v->arr_key_);
            val_free(&v->val_);
            free(v);
            if (vm->var_cnt_ > 0)
                vm->var_cnt_--;
            return;
        }
        pp = &v->next_;
    }
}
static void awk_var_clear_array(struct awk_vm *vm, const char *arr_name)
{
    for (usize i = 0; i < vm->var_nbuckets_; i++)
    {
        struct awk_var **pp = &vm->var_buckets_[i];
        while (*pp)
        {
            struct awk_var *v = *pp;
            if (v->arr_key_ && strcmp(v->name_, arr_name) == 0)
            {
                *pp = v->next_;
                free(v->arr_key_);
                val_free(&v->val_);
                free(v);
                if (vm->var_cnt_ > 0)
                    vm->var_cnt_--;
            }
            else
            {
                pp = &v->next_;
            }
        }
    }
}
static void awk_var_free_all(struct awk_vm *vm)
{
    for (usize i = 0; i < vm->var_nbuckets_; i++)
    {
        struct awk_var *v = vm->var_buckets_[i];
        while (v)
        {
            struct awk_var *nxt = v->next_;
            free(v->arr_key_);
            val_free(&v->val_);
            free(v);
            v = nxt;
        }
    }
    free(vm->var_buckets_);
    vm->var_buckets_ = NULL;
    vm->var_nbuckets_ = 0;
    vm->var_cnt_ = 0;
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
    struct awk_var *v = awk_var_slot(vm, name, key, false);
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
    struct awk_var *v = awk_var_slot(vm, name, key, true);
    if (!v)
    {
        val_free(&nv);
        return;
    }
    val_free(&v->val_);
    v->val_ = nv;
}
#define AWK_RE_MAX_STEPS 2000000U
static const char *ere_match_alt(const char *p, const char *pend, const char *s, u32 *steps);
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
static const char *ere_match_seq(const char *p, const char *pend, const char *s, u32 *steps)
{
    if (*steps >= AWK_RE_MAX_STEPS)
        return NULL;
    (*steps)++;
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
                const char *mid = ere_match_seq(cur, bar, s, steps);
                if (mid)
                {
                    const char *fin = ere_match_seq(rest, pend, mid, steps);
                    if (fin)
                        return fin;
                }
                if (bar >= gend || *steps >= AWK_RE_MAX_STEPS)
                    break;
                cur = bar + 1;
            }
            return NULL;
        }
        if (q == '?')
        {
            const char *mid = ere_match_alt(gstart, gend, s, steps);
            if (mid)
            {
                const char *fin = ere_match_seq(rest, pend, mid, steps);
                if (fin)
                    return fin;
            }
            return ere_match_seq(rest, pend, s, steps);
        }
        // '*' or '+' on a group
        const char *pos = s;
        int cnt = 0;
        const char *stack[256];
        stack[0] = s;
        while (cnt < 255 && *steps < AWK_RE_MAX_STEPS)
        {
            const char *nxt = ere_match_alt(gstart, gend, pos, steps);
            if (!nxt || nxt == pos)
                break;
            pos = nxt;
            stack[++cnt] = pos;
        }
        int min_c = (q == '+') ? 1 : 0;
        for (int k = cnt; k >= min_c && *steps < AWK_RE_MAX_STEPS; k--)
        {
            const char *fin = ere_match_seq(rest, pend, stack[k], steps);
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
        while (scan >= min_s && *steps < AWK_RE_MAX_STEPS)
        {
            const char *fin = ere_match_seq(rest, pend, scan, steps);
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
            const char *fin = ere_match_seq(rest, pend, s + 1, steps);
            if (fin)
                return fin;
        }
        return ere_match_seq(rest, pend, s, steps);
    }
    if (*s && is_ere_single_match(p, alen, *s))
        return ere_match_seq(rest, pend, s + 1, steps);
    return NULL;
}
static const char *ere_match_alt(const char *p, const char *pend, const char *s, u32 *steps)
{
    if (*steps >= AWK_RE_MAX_STEPS)
        return NULL;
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
        const char *res = ere_match_seq(cur, bar, s, steps);
        if (res)
            return res;
        if (bar >= pend || *steps >= AWK_RE_MAX_STEPS)
            break;
        cur = bar + 1;
    }
    return NULL;
}
static bool has_regex_span(const char *pat, const char *txt, const char **out_start, const char **out_end)
{
    if (!pat || !txt)
        return false;
    usize plen = strlen(pat);
    u32 steps = 0;
    if (pat[0] == '^')
    {
        const char *end = ere_match_alt(pat + 1, pat + plen, txt, &steps);
        if (!end)
            return false;
        *out_start = txt;
        *out_end = end;
        return true;
    }
    for (const char *p = txt; steps < AWK_RE_MAX_STEPS; p++)
    {
        const char *end = ere_match_alt(pat, pat + plen, p, &steps);
        if (end)
        {
            *out_start = p;
            *out_end = end;
            return true;
        }
        if (*p == '\0')
            break;
    }
    return false;
}
static bool is_regex_match(const char *pat, const char *txt)
{
    const char *ms = NULL;
    const char *me = NULL;
    return has_regex_span(pat, txt, &ms, &me);
}
static void awk_buf_append(char **out_buf, usize *out_len, usize *out_cap, const char *src, usize n)
{
    if (n == 0)
        return;
    if (*out_len + n + 1 > *out_cap)
    {
        usize ncap = (*out_cap == 0) ? 128 : *out_cap;
        while (ncap < *out_len + n + 1)
            ncap *= 2;
        char *nb = (char *)realloc(*out_buf, ncap);
        if (!nb)
            return;
        *out_buf = nb;
        *out_cap = ncap;
    }
    memcpy(*out_buf + *out_len, src, n);
    *out_len += n;
    (*out_buf)[*out_len] = '\0';
}
static int awk_do_sub(const char *pat, const char *repl, const char *src, bool is_global, char **out_str)
{
    usize cap = strlen(src) + 64;
    usize len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf)
    {
        *out_str = strdup(src);
        return 0;
    }
    buf[0] = '\0';
    int count = 0;
    bool is_anchored = (pat && pat[0] == '^');
    const char *cur = src;
    for (;;)
    {
        if (is_anchored && cur != src)
            break;
        const char *ms = NULL;
        const char *me = NULL;
        if (!has_regex_span(pat, cur, &ms, &me))
            break;
        awk_buf_append(&buf, &len, &cap, cur, (usize)(ms - cur));
        for (const char *rp = repl; *rp; rp++)
        {
            if (*rp == '&')
            {
                awk_buf_append(&buf, &len, &cap, ms, (usize)(me - ms));
            }
            else if (*rp == '\\' && rp[1])
            {
                rp++;
                awk_buf_append(&buf, &len, &cap, rp, 1);
            }
            else
            {
                awk_buf_append(&buf, &len, &cap, rp, 1);
            }
        }
        count++;
        if (!is_global)
        {
            cur = me;
            break;
        }
        if (me == ms)
        {
            if (*me == '\0')
            {
                cur = me;
                break;
            }
            awk_buf_append(&buf, &len, &cap, me, 1);
            cur = me + 1;
        }
        else
        {
            cur = me;
        }
    }
    awk_buf_append(&buf, &len, &cap, cur, strlen(cur));
    *out_str = buf;
    return count;
}
static FILE *awk_open_io(struct awk_vm *vm, const char *path, bool is_pipe, bool is_write, bool is_append)
{
    if (!path || !path[0])
        return NULL;
    for (int i = 0; i < AWK_MAX_IO; i++)
    {
        if (vm->ios_[i].is_used_ && vm->ios_[i].is_pipe_ == is_pipe &&
            vm->ios_[i].is_write_ == is_write && strcmp(vm->ios_[i].path_, path) == 0)
            return vm->ios_[i].fp_;
    }
    int slot = -1;
    for (int i = 0; i < AWK_MAX_IO; i++)
    {
        if (!vm->ios_[i].is_used_)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return NULL;
    FILE *fp = NULL;
    if (is_pipe)
        fp = popen(path, is_write ? "w" : "r");
    else
        fp = fopen(path, is_write ? (is_append ? "a" : "w") : "r");
    if (!fp)
        return NULL;
    vm->ios_[slot].is_used_ = true;
    vm->ios_[slot].is_pipe_ = is_pipe;
    vm->ios_[slot].is_write_ = is_write;
    vm->ios_[slot].path_ = strdup(path);
    vm->ios_[slot].fp_ = fp;
    return fp;
}
static int awk_close_io(struct awk_vm *vm, const char *path)
{
    if (!path)
        return -1;
    for (int i = 0; i < AWK_MAX_IO; i++)
    {
        if (vm->ios_[i].is_used_ && strcmp(vm->ios_[i].path_, path) == 0)
        {
            int rc = vm->ios_[i].is_pipe_ ? pclose(vm->ios_[i].fp_) : fclose(vm->ios_[i].fp_);
            free(vm->ios_[i].path_);
            memset(&vm->ios_[i], 0, sizeof(vm->ios_[i]));
            return rc;
        }
    }
    return -1;
}
static void awk_close_all_io(struct awk_vm *vm)
{
    for (int i = 0; i < AWK_MAX_IO; i++)
    {
        if (vm->ios_[i].is_used_)
        {
            if (vm->ios_[i].is_pipe_)
                pclose(vm->ios_[i].fp_);
            else
                fclose(vm->ios_[i].fp_);
            free(vm->ios_[i].path_);
            memset(&vm->ios_[i], 0, sizeof(vm->ios_[i]));
        }
    }
}
static struct awk_func *awk_find_func(struct awk_vm *vm, const char *name)
{
    for (int i = 0; i < vm->nfuncs_; i++)
    {
        if (strcmp(vm->funcs_[i].name_, name) == 0)
            return &vm->funcs_[i];
    }
    return NULL;
}
static void split_fields(struct awk_vm *vm, const char *line)
{
    for (int i = 0; i < vm->nf_; i++)
    {
        free(vm->fields_[i]);
        vm->fields_[i] = NULL;
    }
    vm->nf_ = 0;
    usize llen = strlen(line);
    if (llen + 1 > vm->line_cap_)
    {
        usize ncap = llen + 1;
        if (ncap < 256)
            ncap = 256;
        char *nb = (char *)realloc(vm->line_, ncap);
        if (nb)
        {
            vm->line_ = nb;
            vm->line_cap_ = ncap;
        }
    }
    if (vm->line_ && vm->line_cap_ > 0)
    {
        usize clen = (llen < vm->line_cap_) ? llen : (vm->line_cap_ - 1);
        memcpy(vm->line_, line, clen);
        vm->line_[clen] = '\0';
    }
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
static struct awk_val eval_concat(struct awk_vm *vm, const char **p);
static void exec_block(struct awk_vm *vm, const char **p);
static struct awk_val awk_call_func(struct awk_vm *vm, const struct awk_func *fn, const struct awk_val *args, int nargs)
{
    bool was_defined[AWK_MAX_FUNC_PARAMS];
    struct awk_val saved[AWK_MAX_FUNC_PARAMS];
    for (int i = 0; i < fn->nparams_; i++)
    {
        struct awk_var *existing = awk_var_slot(vm, fn->params_[i], NULL, false);
        if (existing)
        {
            was_defined[i] = true;
            saved[i] = existing->val_.is_num_ ? val_num(existing->val_.num_) : val_str(existing->val_.str_);
        }
        else
        {
            was_defined[i] = false;
            saved[i] = val_str("");
        }
        if (i < nargs)
            set_var(vm, fn->params_[i], NULL, args[i].is_num_ ? val_num(args[i].num_) : val_str(args[i].str_));
        else
            set_var(vm, fn->params_[i], NULL, val_str(""));
    }
    bool was_returning = vm->is_returning_;
    struct awk_val prev_val = vm->ret_val_;
    vm->is_returning_ = false;
    vm->ret_val_ = val_str("");
    const char *bp = fn->body_;
    exec_block(vm, &bp);
    struct awk_val out = vm->ret_val_;
    vm->is_returning_ = was_returning;
    vm->ret_val_ = prev_val;
    for (int i = 0; i < fn->nparams_; i++)
    {
        if (was_defined[i])
        {
            set_var(vm, fn->params_[i], NULL, saved[i]);
        }
        else
        {
            val_free(&saved[i]);
            awk_var_unlink(vm, fn->params_[i], NULL);
        }
    }
    return out;
}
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
        bool is_match = is_regex_match(pat, vm->line_);
        free(pat);
        return val_num(is_match ? 1.0 : 0.0);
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
        while ((isalnum((u8) * *p) || **p == '_') && n < 63)
            ident[n++] = *(*p)++;
        ident[n] = '\0';
        skip_horiz_ws(p);
        if (strcmp(ident, "getline") == 0)
        {
            char tvar[64];
            tvar[0] = '\0';
            char *tkey = NULL;
            if ((isalpha((u8) * *p) || **p == '_') && !is_kw_match(*p, "in"))
            {
                int tn = 0;
                while ((isalnum((u8) * *p) || **p == '_') && tn < 63)
                    tvar[tn++] = *(*p)++;
                tvar[tn] = '\0';
                skip_horiz_ws(p);
                if (**p == '[')
                {
                    (*p)++;
                    struct awk_val kv = eval_expr(vm, p);
                    tkey = strdup(val_as_str(&kv));
                    val_free(&kv);
                    skip_ws(p);
                    if (**p == ']')
                        (*p)++;
                    skip_horiz_ws(p);
                }
            }
            FILE *gfp = vm->cur_in_;
            if (**p == '<')
            {
                (*p)++;
                skip_ws(p);
                struct awk_val fnv = eval_concat(vm, p);
                gfp = awk_open_io(vm, val_as_str(&fnv), false, false, false);
                val_free(&fnv);
                if (!gfp)
                {
                    free(tkey);
                    return val_num(-1.0);
                }
            }
            if (!gfp)
            {
                free(tkey);
                return val_num(0.0);
            }
            char *lbuf = NULL;
            size_t lcap = 0;
            ssize_t lrd = getline(&lbuf, &lcap, gfp);
            if (lrd < 0)
            {
                free(lbuf);
                free(tkey);
                return val_num(0.0);
            }
            usize llen = (usize)lrd;
            while (llen > 0 && (lbuf[llen - 1] == '\n' || lbuf[llen - 1] == '\r'))
                lbuf[--llen] = '\0';
            if (tvar[0])
                set_var(vm, tvar, tkey, val_str(lbuf));
            else
                split_fields(vm, lbuf);
            free(lbuf);
            free(tkey);
            return val_num(1.0);
        }
        if (**p == '(')
        {
            (*p)++;
            if (strcmp(ident, "sub") == 0 || strcmp(ident, "gsub") == 0)
            {
                bool is_global = (ident[0] == 'g');
                skip_ws(p);
                char *rpat = (**p == '/') ? parse_quoted(p, '/') : NULL;
                struct awk_val pv = rpat ? val_str(rpat) : eval_expr(vm, p);
                free(rpat);
                skip_ws(p);
                if (**p == ',')
                    (*p)++;
                skip_ws(p);
                struct awk_val rv = eval_expr(vm, p);
                skip_ws(p);
                char tname[64];
                tname[0] = '\0';
                char *tkey = NULL;
                bool is_field_tgt = false;
                int fidx = 0;
                if (**p == ',')
                {
                    (*p)++;
                    skip_ws(p);
                    if (**p == '$')
                    {
                        is_field_tgt = true;
                        (*p)++;
                        struct awk_val fiv = eval_primary(vm, p);
                        fidx = (int)val_as_num(&fiv);
                        val_free(&fiv);
                    }
                    else
                    {
                        int tn = 0;
                        while ((isalnum((u8) * *p) || **p == '_') && tn < 63)
                            tname[tn++] = *(*p)++;
                        tname[tn] = '\0';
                        skip_horiz_ws(p);
                        if (**p == '[')
                        {
                            (*p)++;
                            struct awk_val kv = eval_expr(vm, p);
                            tkey = strdup(val_as_str(&kv));
                            val_free(&kv);
                            skip_ws(p);
                            if (**p == ']')
                                (*p)++;
                        }
                    }
                }
                skip_ws(p);
                if (**p == ')')
                    (*p)++;
                struct awk_val orig;
                if (tname[0])
                    orig = get_var(vm, tname, tkey);
                else if (is_field_tgt)
                    orig = val_str(get_field(vm, fidx));
                else
                    orig = val_str(vm->line_);
                char *replaced = NULL;
                int nsub = awk_do_sub(val_as_str(&pv), val_as_str(&rv), val_as_str(&orig), is_global, &replaced);
                if (tname[0])
                    set_var(vm, tname, tkey, val_str(replaced ? replaced : ""));
                else if (is_field_tgt && fidx >= 1 && fidx <= vm->nf_)
                {
                    free(vm->fields_[fidx - 1]);
                    vm->fields_[fidx - 1] = strdup(replaced ? replaced : "");
                }
                else
                    split_fields(vm, replaced ? replaced : "");
                free(replaced);
                free(tkey);
                val_free(&orig);
                val_free(&pv);
                val_free(&rv);
                return val_num((double)nsub);
            }
            if (strcmp(ident, "split") == 0)
            {
                struct awk_val sv = eval_expr(vm, p);
                skip_ws(p);
                if (**p == ',')
                    (*p)++;
                skip_ws(p);
                char arr_name[64];
                int an = 0;
                while ((isalnum((u8) * *p) || **p == '_') && an < 63)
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
                awk_var_clear_array(vm, arr_name);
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
            struct awk_val args[64];
            int nargs = 0;
            skip_ws(p);
            while (**p && **p != ')' && nargs < 64)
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
            else if (strcmp(ident, "close") == 0 && nargs >= 1)
            {
                val_free(&res);
                res = val_num((double)awk_close_io(vm, val_as_str(&args[0])));
            }
            else
            {
                struct awk_func *fn = awk_find_func(vm, ident);
                if (fn)
                {
                    val_free(&res);
                    res = awk_call_func(vm, fn, args, nargs);
                }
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
        while ((isalnum((u8) * *p) || **p == '_') && n < 63)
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
            while ((isalnum((u8) * *p) || **p == '_') && an < 63)
                arr_name[an++] = *(*p)++;
            arr_name[an] = '\0';
            bool is_found = awk_var_slot(vm, arr_name, val_as_str(&v), false) != NULL;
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
            bool is_match = is_regex_match(val_as_str(&pv), val_as_str(&v));
            val_free(&pv);
            val_free(&v);
            v = val_num((neg ? !is_match : is_match) ? 1.0 : 0.0);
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
        else if ((*p)[0] == '>' && (*p)[1] != '>')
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
static void skip_paren_group(const char **p)
{
    skip_ws(p);
    if (**p != '(')
        return;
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
        else if (c == '"' || c == '\'')
            q = c;
        else if (c == '(')
            d++;
        else if (c == ')')
            d--;
    }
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
    if (is_kw_match(*p, "if"))
    {
        (*p) += 2;
        skip_paren_group(p);
        skip_stmt_block(p);
        skip_ws(p);
        if (is_kw_match(*p, "else"))
        {
            (*p) += 4;
            skip_stmt_block(p);
        }
        return;
    }
    if (is_kw_match(*p, "while"))
    {
        (*p) += 5;
        skip_paren_group(p);
        skip_stmt_block(p);
        return;
    }
    if (is_kw_match(*p, "for"))
    {
        (*p) += 3;
        skip_paren_group(p);
        skip_stmt_block(p);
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
    if (vm->exiting_ || vm->next_rec_ || vm->is_loop_break_ || vm->is_loop_cont_ || vm->is_returning_)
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
        skip_horiz_ws(p);
        char *obuf = NULL;
        usize olen = 0;
        usize ocap = 0;
        if (**p == '\0' || **p == ';' || **p == '\n' || **p == '}' ||
            **p == '|' || (**p == '>' && (*p)[1] == '>'))
        {
            awk_buf_append(&obuf, &olen, &ocap, vm->line_, strlen(vm->line_));
        }
        else
        {
            bool first = true;
            for (;;)
            {
                struct awk_val v = eval_expr(vm, p);
                if (!first)
                    awk_buf_append(&obuf, &olen, &ocap, vm->ofs_, strlen(vm->ofs_));
                const char *vs = val_as_str(&v);
                awk_buf_append(&obuf, &olen, &ocap, vs, strlen(vs));
                val_free(&v);
                first = false;
                skip_horiz_ws(p);
                if (**p == ',')
                {
                    (*p)++;
                    skip_ws(p);
                    continue;
                }
                break;
            }
        }
        awk_buf_append(&obuf, &olen, &ocap, vm->ors_, strlen(vm->ors_));
        skip_horiz_ws(p);
        FILE *out_fp = stdout;
        if (**p == '|' && (*p)[1] != '|')
        {
            (*p)++;
            skip_ws(p);
            struct awk_val cmdv = eval_concat(vm, p);
            out_fp = awk_open_io(vm, val_as_str(&cmdv), true, true, false);
            val_free(&cmdv);
        }
        else if ((*p)[0] == '>' && (*p)[1] == '>')
        {
            (*p) += 2;
            skip_ws(p);
            struct awk_val fnv = eval_concat(vm, p);
            out_fp = awk_open_io(vm, val_as_str(&fnv), false, true, true);
            val_free(&fnv);
        }
        if (out_fp && obuf)
        {
            fputs(obuf, out_fp);
            if (out_fp != stdout)
                fflush(out_fp);
        }
        free(obuf);
        if (**p == ';')
            (*p)++;
        return;
    }
    if (is_kw_match(*p, "printf"))
    {
        (*p) += 6;
        struct awk_val fmtv = eval_expr(vm, p);
        const char *fmt = val_as_str(&fmtv);
        struct awk_val args[64];
        int nargs = 0;
        skip_horiz_ws(p);
        while (**p == ',' && nargs < 64)
        {
            (*p)++;
            skip_ws(p);
            args[nargs++] = eval_expr(vm, p);
            skip_horiz_ws(p);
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
                // whitelist safe flags/width/precision; block '*' and length mods
                while (*f && strchr("-+ #0", *f) && sp < 26)
                    spec[sp++] = *f++;
                while (*f >= '0' && *f <= '9' && sp < 26)
                    spec[sp++] = *f++;
                if (*f == '.' && sp < 26)
                {
                    spec[sp++] = *f++;
                    while (*f >= '0' && *f <= '9' && sp < 26)
                        spec[sp++] = *f++;
                }
                char conv = *f;
                if (!conv)
                    break;
                spec[sp++] = conv;
                spec[sp] = '\0';
                bool is_valid_conv = (conv == 's' || conv == 'c' ||
                                      conv == 'd' || conv == 'i' || conv == 'u' ||
                                      conv == 'o' || conv == 'x' || conv == 'X' ||
                                      conv == 'f' || conv == 'F' || conv == 'e' ||
                                      conv == 'E' || conv == 'g' || conv == 'G');
                if (!is_valid_conv)
                {
                    fputs(spec, stdout);
                    continue;
                }
                bool is_temp_av = (ai >= nargs);
                struct awk_val av = !is_temp_av ? args[ai++] : val_str("");
                if (conv == 's')
                    printf(spec, val_as_str(&av));
                else if (conv == 'd' || conv == 'i')
                    printf(spec, (int)val_as_num(&av));
                else if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o')
                    printf(spec, (unsigned int)val_as_num(&av));
                else if (conv == 'c')
                    putchar((int)val_as_num(&av));
                else
                    printf(spec, val_as_num(&av));
                if (is_temp_av)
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
            usize kcap = vm->var_cnt_ ? vm->var_cnt_ : 1;
            char **keys = (char **)malloc(kcap * sizeof(char *));
            usize nkeys = 0;
            if (keys)
            {
                for (usize bi = 0; bi < vm->var_nbuckets_; bi++)
                {
                    for (struct awk_var *v = vm->var_buckets_[bi]; v; v = v->next_)
                    {
                        if (v->arr_key_ && strcmp(v->name_, arr_name) == 0 && nkeys < kcap)
                            keys[nkeys++] = strdup(v->arr_key_);
                    }
                }
                for (usize ki = 0; ki < nkeys; ki++)
                {
                    if (vm->exiting_ || vm->next_rec_ || vm->is_returning_)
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
                for (usize ki = 0; ki < nkeys; ki++)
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
            if (!is_ok || vm->exiting_ || vm->next_rec_ || vm->is_returning_)
                break;
            const char *bp = body_p;
            exec_stmt(vm, &bp);
            if (vm->exiting_ || vm->next_rec_ || vm->is_returning_)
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
            if (!ok || vm->exiting_ || vm->next_rec_ || vm->is_returning_)
            {
                skip_stmt_block(p);
                break;
            }
            exec_stmt(vm, p);
            if (vm->is_returning_)
            {
                *p = body_p;
                skip_stmt_block(p);
                break;
            }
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
    if (is_kw_match(*p, "return"))
    {
        (*p) += 6;
        skip_horiz_ws(p);
        val_free(&vm->ret_val_);
        if (**p && **p != ';' && **p != '\n' && **p != '}')
            vm->ret_val_ = eval_expr(vm, p);
        else
            vm->ret_val_ = val_str("");
        vm->is_returning_ = true;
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
    while (**p && **p != '}' && !vm->exiting_ && !vm->next_rec_ && !vm->is_loop_break_ && !vm->is_loop_cont_ && !vm->is_returning_)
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
static int parse_program(struct awk_vm *vm, const char *prog, struct awk_rule *rules)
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
        if (is_kw_match(p, "function") || is_kw_match(p, "func"))
        {
            p += is_kw_match(p, "function") ? 8 : 4;
            skip_ws(&p);
            char fname[64];
            int fnlen = 0;
            while ((isalnum((u8)*p) || *p == '_') && fnlen < 63)
                fname[fnlen++] = *p++;
            fname[fnlen] = '\0';
            skip_ws(&p);
            struct awk_func *fn = (vm->nfuncs_ < AWK_MAX_FUNCS) ? &vm->funcs_[vm->nfuncs_] : NULL;
            if (fn)
            {
                memset(fn, 0, sizeof(*fn));
                snprintf(fn->name_, sizeof(fn->name_), "%s", fname);
            }
            if (*p == '(')
            {
                p++;
                for (;;)
                {
                    skip_ws(&p);
                    if (*p == ')' || *p == '\0')
                        break;
                    char pname[64];
                    int pn = 0;
                    while ((isalnum((u8)*p) || *p == '_') && pn < 63)
                        pname[pn++] = *p++;
                    pname[pn] = '\0';
                    if (fn && pn > 0 && fn->nparams_ < AWK_MAX_FUNC_PARAMS)
                        snprintf(fn->params_[fn->nparams_++], 64, "%s", pname);
                    skip_ws(&p);
                    if (*p == ',')
                        p++;
                    else
                        break;
                }
                if (*p == ')')
                    p++;
            }
            skip_ws(&p);
            if (*p == '{')
            {
                const char *bs = p;
                skip_stmt_block(&p);
                usize blen = (usize)(p - bs);
                if (fn)
                {
                    fn->body_ = (char *)malloc(blen + 1);
                    if (fn->body_)
                    {
                        memcpy(fn->body_, bs, blen);
                        fn->body_[blen] = '\0';
                        vm->nfuncs_++;
                    }
                }
            }
            continue;
        }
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
    vm->line_ = (char *)calloc(1, 256);
    vm->line_cap_ = vm->line_ ? 256 : 0;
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
    struct awk_rule *rules = (struct awk_rule *)calloc(AWK_MAX_RULES, sizeof(*rules));
    if (!rules)
    {
        free(vm->line_);
        free(prog_text);
        free(vm);
        return 1;
    }
    int nrules = parse_program(vm, prog_text ? prog_text : "", rules);
    run_rules_pass(vm, rules, nrules, 1);
    bool need_records = false;
    for (int i = 0; i < nrules; i++)
        if (rules[i].kind_ == 0 || rules[i].kind_ == 2)
            need_records = true;
    if (need_records && !vm->exiting_)
    {
        int nfiles = argc - argi;
        char *line = NULL;
        size_t lcap = 0;
        for (int f = 0; f < (nfiles > 0 ? nfiles : 1) && !vm->exiting_; f++)
        {
            const char *fname = (nfiles > 0) ? argv[argi + f] : "-";
            FILE *in = (strcmp(fname, "-") == 0) ? stdin : fopen(fname, "r");
            if (!in)
                continue;
            vm->cur_in_ = in;
            vm->filename_ = fname;
            ssize_t lrd;
            while ((lrd = getline(&line, &lcap, in)) >= 0 && !vm->exiting_)
            {
                usize len = (usize)lrd;
                while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                    line[--len] = '\0';
                vm->nr_++;
                vm->next_rec_ = false;
                split_fields(vm, line);
                run_rules_pass(vm, rules, nrules, 0);
            }
            vm->cur_in_ = NULL;
            if (in != stdin)
                fclose(in);
        }
        free(line);
    }
    vm->exiting_ = false;
    run_rules_pass(vm, rules, nrules, 2);
    awk_close_all_io(vm);
    val_free(&vm->ret_val_);
    int rc = vm->exit_code_;
    for (int i = 0; i < vm->nfuncs_; i++)
        free(vm->funcs_[i].body_);
    for (int i = 0; i < nrules; i++)
    {
        free(rules[i].pat_);
        free(rules[i].body_);
    }
    free(rules);
    for (int i = 0; i < vm->nf_; i++)
        free(vm->fields_[i]);
    awk_var_free_all(vm);
    free(vm->line_);
    free(prog_text);
    free(vm);
    return rc;
}

// end