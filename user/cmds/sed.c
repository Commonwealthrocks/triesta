// sed.c
// last updated: 26/12/2026
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <triesta_types.h>
#include <unistd.h>
#include "cmd_common.h"
#define SED_MAX_GROUPS 10
#define SED_RE_MAX_STEPS 2000000U
struct sed_match
{
    int so_[SED_MAX_GROUPS];
    int eo_[SED_MAX_GROUPS];
};
struct sed_re_ctx
{
    const char *base_;
    bool icase_;
    bool ere_;
    int next_grp_;
    int grp_stack_[SED_MAX_GROUPS];
    int grp_top_;
    u32 *steps_;
    struct sed_match m_;
};
static bool re_atom_match(const char *p, char ch, bool icase, int *out_step)
{
    if (ch == '\0')
        return false;
    if (p[0] == '.')
    {
        *out_step = 1;
        return true;
    }
    if (p[0] == '\\' && p[1])
    {
        *out_step = 2;
        char c = p[1];
        if (c == 't')
            c = '\t';
        else if (c == 'n')
            c = '\n';
        else if (c == 'r')
            c = '\r';
        if (icase)
            return tolower((unsigned char)c) == tolower((unsigned char)ch);
        return c == ch;
    }
    if (p[0] == '[')
    {
        int i = 1;
        bool is_neg = false;
        if (p[i] == '^')
        {
            is_neg = true;
            i++;
        }
        bool is_hit = false;
        u8 uc = icase ? (u8)tolower((u8)ch) : (u8)ch;
        if (p[i] == ']')
        {
            if (uc == (u8)']')
                is_hit = true;
            i++;
        }
        while (p[i] && p[i] != ']')
        {
            if (p[i] == '[' && p[i + 1] == ':')
            {
                const char *e = strstr(p + i + 2, ":]");
                if (e)
                {
                    char cls[16];
                    usize cl = (usize)(e - (p + i + 2));
                    if (cl >= sizeof(cls))
                        cl = sizeof(cls) - 1;
                    memcpy(cls, p + i + 2, cl);
                    cls[cl] = '\0';
                    if (strcmp(cls, "space") == 0 && isspace((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "digit") == 0 && isdigit((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "alpha") == 0 && isalpha((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "alnum") == 0 && isalnum((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "lower") == 0 && islower((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "upper") == 0 && isupper((u8)ch))
                        is_hit = true;
                    else if (strcmp(cls, "blank") == 0 && (ch == ' ' || ch == '\t'))
                        is_hit = true;
                    i = (int)((e + 2) - p);
                    continue;
                }
            }
            if (p[i + 1] == '-' && p[i + 2] && p[i + 2] != ']')
            {
                u8 lo = icase ? (u8)tolower((u8)p[i]) : (u8)p[i];
                u8 hi = icase ? (u8)tolower((u8)p[i + 2]) : (u8)p[i + 2];
                if (uc >= lo && uc <= hi)
                    is_hit = true;
                i += 3;
            }
            else
            {
                u8 cc = icase ? (u8)tolower((u8)p[i]) : (u8)p[i];
                if (uc == cc)
                    is_hit = true;
                i++;
            }
        }
        if (p[i] == ']')
        {
            *out_step = i + 1;
            return is_neg ? !is_hit : is_hit;
        }
    }
    *out_step = 1;
    if (icase)
        return tolower((u8)p[0]) == tolower((u8)ch);
    return p[0] == ch;
}
static int re_atom_len(const char *p)
{
    if (p[0] == '\\' && p[1])
        return 2;
    if (p[0] == '[')
    {
        int i = 1;
        if (p[i] == '^')
            i++;
        if (p[i] == ']')
            i++;
        while (p[i] && p[i] != ']')
        {
            if (p[i] == '[' && p[i + 1] == ':')
            {
                const char *e = strstr(p + i + 2, ":]");
                if (e)
                {
                    i = (int)((e + 2) - p);
                    continue;
                }
            }
            i++;
        }
        if (p[i] == ']')
            return i + 1;
    }
    return 1;
}
static const char *re_match_here(const char *p, const char *s, struct sed_re_ctx *ctx)
{
    if (ctx->steps_ && (*ctx->steps_)++ >= SED_RE_MAX_STEPS)
        return NULL;
    if (*p == '\0')
        return s;
    if (p[0] == '$' && p[1] == '\0')
        return (*s == '\0') ? s : NULL;
    if ((!ctx->ere_ && p[0] == '\\' && p[1] == '(') || (ctx->ere_ && p[0] == '('))
    {
        int skip = ctx->ere_ ? 1 : 2;
        if (ctx->next_grp_ < SED_MAX_GROUPS && ctx->grp_top_ < SED_MAX_GROUPS)
        {
            int g = ctx->next_grp_++;
            ctx->grp_stack_[ctx->grp_top_++] = g;
            ctx->m_.so_[g] = (int)(s - ctx->base_);
        }
        return re_match_here(p + skip, s, ctx);
    }
    if ((!ctx->ere_ && p[0] == '\\' && p[1] == ')') || (ctx->ere_ && p[0] == ')'))
    {
        int skip = ctx->ere_ ? 1 : 2;
        if (ctx->grp_top_ > 0)
        {
            int g = ctx->grp_stack_[--ctx->grp_top_];
            ctx->m_.eo_[g] = (int)(s - ctx->base_);
        }
        return re_match_here(p + skip, s, ctx);
    }
    int step = re_atom_len(p);
    char q = p[step];
    bool is_star = (q == '*');
    bool is_plus = (ctx->ere_ && q == '+') || (!ctx->ere_ && q == '\\' && p[step + 1] == '+');
    bool is_qmark = (ctx->ere_ && q == '?') || (!ctx->ere_ && q == '\\' && p[step + 1] == '?');
    int qlen = (is_star || (ctx->ere_ && (is_plus || is_qmark))) ? 1 : ((is_plus || is_qmark) ? 2 : 0);
    // parse interval quantifier \{m\} or \{m,n\} (or {m,n} in ERE)
    bool is_br = (ctx->ere_ && q == '{') || (!ctx->ere_ && q == '\\' && p[step + 1] == '{');
    if (is_br)
    {
        const char *bp = p + step + (ctx->ere_ ? 1 : 2);
        if (isdigit((u8)*bp))
        {
            char *ep = NULL;
            int lo = (int)strtol(bp, &ep, 10);
            int hi = lo;
            if (*ep == ',')
            {
                ep++;
                if (isdigit((u8)*ep))
                    hi = (int)strtol(ep, &ep, 10);
                else
                    hi = 1000000;
            }
            int close_len = 0;
            if (ctx->ere_ && *ep == '}')
                close_len = 1;
            else if (!ctx->ere_ && ep[0] == '\\' && ep[1] == '}')
                close_len = 2;
            if (close_len > 0)
            {
                const char *after = ep + close_len;
                const char *scan = s;
                int cnt = 0, dummy = 0;
                while (*scan && cnt < hi && re_atom_match(p, *scan, ctx->icase_, &dummy))
                {
                    scan++;
                    cnt++;
                }
                if (cnt < lo)
                    return NULL;
                const char *min_pos = s + lo;
                while (scan >= min_pos)
                {
                    struct sed_re_ctx saved = *ctx;
                    const char *res = re_match_here(after, scan, ctx);
                    if (res)
                        return res;
                    *ctx = saved;
                    if (scan == min_pos)
                        break;
                    scan--;
                }
                return NULL;
            }
        }
    }
    if (is_star || is_plus)
    {
        const char *scan = s;
        int dummy = 0;
        while (*scan && re_atom_match(p, *scan, ctx->icase_, &dummy))
            scan++;
        const char *min_pos = is_plus ? (s + 1) : s;
        if (is_plus && scan < min_pos)
            return NULL;
        while (scan >= min_pos)
        {
            struct sed_re_ctx saved = *ctx;
            const char *res = re_match_here(p + step + qlen, scan, ctx);
            if (res)
                return res;
            *ctx = saved;
            if (scan == min_pos)
                break;
            scan--;
        }
        return NULL;
    }
    if (is_qmark)
    {
        int dummy = 0;
        if (*s && re_atom_match(p, *s, ctx->icase_, &dummy))
        {
            struct sed_re_ctx saved = *ctx;
            const char *res = re_match_here(p + step + qlen, s + 1, ctx);
            if (res)
                return res;
            *ctx = saved;
        }
        return re_match_here(p + step + qlen, s, ctx);
    }
    int dummy = 0;
    if (*s && re_atom_match(p, *s, ctx->icase_, &dummy))
        return re_match_here(p + step, s + 1, ctx);
    return NULL;
}
static bool sed_re_search(const char *pat, const char *str, int start_off, bool icase, bool ere, struct sed_match *out_m)
{
    bool anchored = (pat[0] == '^');
    const char *p = anchored ? (pat + 1) : pat;
    int slen = (int)strlen(str);
    int begin = start_off;
    int limit = anchored ? (start_off == 0 ? 0 : -1) : slen;
    u32 steps = 0;
    for (int pos = begin; pos <= limit && steps < SED_RE_MAX_STEPS; pos++)
    {
        struct sed_re_ctx ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.base_ = str;
        ctx.icase_ = icase;
        ctx.ere_ = ere;
        ctx.next_grp_ = 1;
        ctx.steps_ = &steps;
        for (int g = 0; g < SED_MAX_GROUPS; g++)
        {
            ctx.m_.so_[g] = -1;
            ctx.m_.eo_[g] = -1;
        }
        const char *end = re_match_here(p, str + pos, &ctx);
        if (end)
        {
            ctx.m_.so_[0] = pos;
            ctx.m_.eo_[0] = (int)(end - str);
            if (out_m)
                *out_m = ctx.m_;
            return true;
        }
    }
    return false;
}
enum addr_kind
{
    ADDR_NONE = 0,
    ADDR_LINE,
    ADDR_LAST,
    ADDR_REGEX
};
struct sed_addr
{
    enum addr_kind kind_;
    int line_;
    char *pat_;
};
struct sed_cmd
{
    struct sed_addr a1_;
    struct sed_addr a2_;
    bool in_range_;
    bool negate_;
    char op_;
    char *pat_;
    char *repl_;
    bool flag_g_;
    bool flag_p_;
    bool flag_i_;
    int nth_;
    int block_end_;
};
static struct sed_cmd *cmds__ = NULL;
static int ncmds__ = 0;
static int cmds_cap__ = 0;
static bool opt_quiet__ = false;
static bool opt_ere__ = false;
static char *last_re__ = NULL;
static const char *sed_str(const char *s)
{
    return s ? s : "";
}
static void sed_set_last_re(const char *pat)
{
    if (!pat || !pat[0])
        return;
    char *dup = strdup(pat);
    if (!dup)
        return;
    free(last_re__);
    last_re__ = dup;
}
static struct sed_cmd *sed_alloc_cmd(void)
{
    if (ncmds__ >= cmds_cap__)
    {
        int ncap = (cmds_cap__ > 0) ? (cmds_cap__ * 2) : 64;
        struct sed_cmd *nc = (struct sed_cmd *)realloc(cmds__, (usize)ncap * sizeof(*nc));
        if (!nc)
            return NULL;
        cmds__ = nc;
        cmds_cap__ = ncap;
    }
    struct sed_cmd *c = &cmds__[ncmds__];
    memset(c, 0, sizeof(*c));
    c->block_end_ = -1;
    return c;
}
static void sed_free_cmds(void)
{
    for (int i = 0; i < ncmds__; i++)
    {
        free(cmds__[i].a1_.pat_);
        free(cmds__[i].a2_.pat_);
        free(cmds__[i].pat_);
        free(cmds__[i].repl_);
    }
    free(cmds__);
    cmds__ = NULL;
    ncmds__ = 0;
    cmds_cap__ = 0;
    free(last_re__);
    last_re__ = NULL;
}
static const char *parse_delim(const char *p, char delim, char **out_ptr)
{
    usize cap = 64;
    usize o = 0;
    char *out = (char *)malloc(cap);
    if (!out)
    {
        *out_ptr = NULL;
        while (*p && *p != delim)
        {
            if (*p == '\\' && p[1])
                p += 2;
            else
                p++;
        }
        return (*p == delim) ? (p + 1) : p;
    }
    while (*p && *p != delim)
    {
        if (o + 3 >= cap)
        {
            usize ncap = cap * 2;
            char *nb = (char *)realloc(out, ncap);
            if (!nb)
                break;
            out = nb;
            cap = ncap;
        }
        if (*p == '\\' && p[1])
        {
            if (p[1] == delim)
            {
                out[o++] = delim;
                p += 2;
                continue;
            }
            out[o++] = p[0];
            out[o++] = p[1];
            p += 2;
            continue;
        }
        out[o++] = *p++;
    }
    out[o] = '\0';
    *out_ptr = out;
    return (*p == delim) ? (p + 1) : p;
}
static char *sed_dup_range(const char *start, usize len)
{
    char *out = (char *)malloc(len + 1);
    if (!out)
        return NULL;
    if (len > 0)
        memcpy(out, start, len);
    out[len] = '\0';
    return out;
}
static const char *parse_addr(const char *p, struct sed_addr *a)
{
    memset(a, 0, sizeof(*a));
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '$')
    {
        a->kind_ = ADDR_LAST;
        return p + 1;
    }
    if (isdigit((unsigned char)*p))
    {
        a->kind_ = ADDR_LINE;
        a->line_ = (int)strtol(p, (char **)&p, 10);
        return p;
    }
    if (*p == '/')
    {
        a->kind_ = ADDR_REGEX;
        return parse_delim(p + 1, '/', &a->pat_);
    }
    return p;
}
static void parse_script(const char *s)
{
    const char *p = s;
    int brace_stack[256];
    int brace_top = 0;
    while (*p)
    {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ';')
            p++;
        if (!*p)
            break;
        if (*p == '#')
        {
            while (*p && *p != '\n')
                p++;
            continue;
        }
        if (*p == '}')
        {
            p++;
            if (brace_top > 0)
            {
                int open_idx = brace_stack[--brace_top];
                cmds__[open_idx].block_end_ = ncmds__ - 1;
            }
            continue;
        }
        struct sed_cmd *c = sed_alloc_cmd();
        if (!c)
            break;
        p = parse_addr(p, &c->a1_);
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == ',')
        {
            p = parse_addr(p + 1, &c->a2_);
            while (*p == ' ' || *p == '\t')
                p++;
        }
        if (*p == '!')
        {
            c->negate_ = true;
            p++;
            while (*p == ' ' || *p == '\t')
                p++;
        }
        if (!*p)
            break;
        c->op_ = *p++;
        if (c->op_ == '{')
        {
            if (brace_top < 256)
                brace_stack[brace_top++] = ncmds__;
            c->block_end_ = 0x7fffffff;
        }
        else if (c->op_ == ':' || c->op_ == 'b' || c->op_ == 't')
        {
            while (*p == ' ' || *p == '\t')
                p++;
            const char *start = p;
            while (*p && *p != '\n' && *p != '\r' && *p != ';' && *p != '}' && *p != ' ' && *p != '\t')
                p++;
            c->pat_ = sed_dup_range(start, (usize)(p - start));
        }
        else if (c->op_ == 's' && *p)
        {
            char d = *p++;
            p = parse_delim(p, d, &c->pat_);
            p = parse_delim(p, d, &c->repl_);
            while (*p && *p != ';' && *p != '\n' && *p != '\r' && *p != ' ' && *p != '\t' && *p != '}')
            {
                if (*p == 'g')
                    c->flag_g_ = true;
                else if (*p == 'p')
                    c->flag_p_ = true;
                else if (*p == 'i' || *p == 'I')
                    c->flag_i_ = true;
                else if (isdigit((unsigned char)*p))
                    c->nth_ = atoi(p);
                p++;
            }
        }
        else if (c->op_ == 'y' && *p)
        {
            char d = *p++;
            p = parse_delim(p, d, &c->pat_);
            p = parse_delim(p, d, &c->repl_);
        }
        else if (c->op_ == 'a' || c->op_ == 'i' || c->op_ == 'c')
        {
            if (*p == '\\')
                p++;
            if (*p == '\n')
                p++;
            const char *start = p;
            while (*p && *p != '\n')
                p++;
            c->repl_ = sed_dup_range(start, (usize)(p - start));
        }
        else if (c->op_ == 'r' || c->op_ == 'w')
        {
            while (*p == ' ' || *p == '\t')
                p++;
            const char *start = p;
            while (*p && *p != '\n' && *p != '\r')
                p++;
            usize o = (usize)(p - start);
            while (o > 0 && (start[o - 1] == ' ' || start[o - 1] == '\t'))
                o--;
            c->repl_ = sed_dup_range(start, o);
        }
        ncmds__++;
    }
    while (brace_top > 0)
        cmds__[brace_stack[--brace_top]].block_end_ = ncmds__ - 1;
}
static bool addr_matches(const struct sed_addr *a, int line_no, bool is_last, const char *pat_space)
{
    if (a->kind_ == ADDR_NONE)
        return true;
    if (a->kind_ == ADDR_LINE)
        return line_no == a->line_;
    if (a->kind_ == ADDR_LAST)
        return is_last;
    if (a->kind_ == ADDR_REGEX)
    {
        const char *ap = sed_str(a->pat_);
        const char *rp = ap[0] ? ap : sed_str(last_re__);
        if (ap[0])
            sed_set_last_re(ap);
        return rp[0] ? sed_re_search(rp, pat_space, 0, false, opt_ere__, NULL) : false;
    }
    return false;
}
static bool cmd_matches(struct sed_cmd *c, int line_no, bool is_last, const char *pat_space)
{
    bool m = false;
    if (c->a1_.kind_ == ADDR_NONE)
        m = true;
    else if (c->a2_.kind_ == ADDR_NONE)
        m = addr_matches(&c->a1_, line_no, is_last, pat_space);
    else
    {
        if (!c->in_range_)
        {
            if (addr_matches(&c->a1_, line_no, is_last, pat_space))
            {
                c->in_range_ = true;
                m = true;
                if (c->a2_.kind_ == ADDR_LINE && line_no >= c->a2_.line_)
                    c->in_range_ = false;
            }
        }
        else
        {
            m = true;
            if (addr_matches(&c->a2_, line_no, is_last, pat_space))
                c->in_range_ = false;
        }
    }
    return c->negate_ ? !m : m;
}
static bool do_subst(const struct sed_cmd *c, char **io_buf)
{
    const char *cp = sed_str(c->pat_);
    const char *pat = cp[0] ? cp : sed_str(last_re__);
    if (cp[0])
        sed_set_last_re(cp);
    if (!pat[0])
        return false;
    const char *src = *io_buf;
    usize cap = strlen(src) * 2 + 256;
    char *out = (char *)malloc(cap);
    if (!out)
        return false;
    usize o = 0;
    int pos = 0;
    int slen = (int)strlen(src);
    int occ = 0;
    bool did_sub = false;
    while (pos <= slen)
    {
        struct sed_match m;
        if (!sed_re_search(pat, src, pos, c->flag_i_, opt_ere__, &m))
            break;
        occ++;
        if (c->nth_ > 0 && occ < c->nth_)
        {
            int adv = (m.eo_[0] > pos) ? m.eo_[0] : (pos + 1);
            if (adv > slen)
                adv = slen;
            usize chunk = (usize)(adv - pos);
            if (o + chunk + 64 >= cap)
            {
                usize ncap = (o + chunk + 256) * 2;
                char *nb = (char *)realloc(out, ncap);
                if (!nb)
                {
                    free(out);
                    return false;
                }
                out = nb;
                cap = ncap;
            }
            memcpy(out + o, src + pos, chunk);
            o += chunk;
            pos = adv;
            continue;
        }
        usize pre = (usize)(m.so_[0] - pos);
        if (o + pre + 256 >= cap)
        {
            usize ncap = (o + pre + 512) * 2;
            char *nb = (char *)realloc(out, ncap);
            if (!nb)
            {
                free(out);
                return false;
            }
            out = nb;
            cap = ncap;
        }
        memcpy(out + o, src + pos, pre);
        o += pre;
        for (const char *r = sed_str(c->repl_); *r; r++)
        {
            if (o + 256 >= cap)
            {
                usize ncap = cap * 2;
                char *nb = (char *)realloc(out, ncap);
                if (!nb)
                {
                    free(out);
                    return false;
                }
                out = nb;
                cap = ncap;
            }
            if (*r == '&')
            {
                int ml = m.eo_[0] - m.so_[0];
                if (ml > 0)
                {
                    if (o + (usize)ml + 64 >= cap)
                    {
                        usize ncap = (o + (usize)ml + 256) * 2;
                        char *nb = (char *)realloc(out, ncap);
                        if (!nb)
                        {
                            free(out);
                            return false;
                        }
                        out = nb;
                        cap = ncap;
                    }
                    memcpy(out + o, src + m.so_[0], (usize)ml);
                    o += (usize)ml;
                }
            }
            else if (*r == '\\' && r[1])
            {
                r++;
                if (*r >= '1' && *r <= '9')
                {
                    int g = *r - '0';
                    if (m.so_[g] >= 0 && m.eo_[g] >= m.so_[g])
                    {
                        int gl = m.eo_[g] - m.so_[g];
                        if (o + (usize)gl + 64 >= cap)
                        {
                            usize ncap = (o + (usize)gl + 256) * 2;
                            char *nb = (char *)realloc(out, ncap);
                            if (!nb)
                            {
                                free(out);
                                return false;
                            }
                            out = nb;
                            cap = ncap;
                        }
                        memcpy(out + o, src + m.so_[g], (usize)gl);
                        o += (usize)gl;
                    }
                }
                else if (*r == 'n')
                    out[o++] = '\n';
                else if (*r == 't')
                    out[o++] = '\t';
                else if (*r == 'r')
                    out[o++] = '\r';
                else
                    out[o++] = *r;
            }
            else
            {
                out[o++] = *r;
            }
        }
        did_sub = true;
        if (m.eo_[0] == m.so_[0])
        {
            if (m.eo_[0] < slen)
                out[o++] = src[m.eo_[0]];
            pos = m.eo_[0] + 1;
        }
        else
        {
            pos = m.eo_[0];
        }
        if (!c->flag_g_)
            break;
    }
    if (pos < slen)
    {
        usize rem = (usize)(slen - pos);
        if (o + rem + 2 >= cap)
        {
            usize ncap = o + rem + 64;
            char *nb = (char *)realloc(out, ncap);
            if (!nb)
            {
                free(out);
                return false;
            }
            out = nb;
            cap = ncap;
        }
        memcpy(out + o, src + pos, rem);
        o += rem;
    }
    out[o] = '\0';
    free(*io_buf);
    *io_buf = out;
    return did_sub;
}
static int grp_label(const char *name)
{
    for (int i = 0; i < ncmds__; i++)
        if (cmds__[i].op_ == ':' && strcmp(sed_str(cmds__[i].pat_), name) == 0)
            return i;
    return -1;
}
static void append_with_nl(char **io_dst, const char *tail)
{
    usize dl = *io_dst ? strlen(*io_dst) : 0;
    usize tl = tail ? strlen(tail) : 0;
    char *nb = (char *)malloc(dl + 1 + tl + 1);
    if (!nb)
        return;
    if (dl > 0)
        memcpy(nb, *io_dst, dl);
    nb[dl] = '\n';
    if (tl > 0)
        memcpy(nb + dl + 1, tail, tl);
    nb[dl + 1 + tl] = '\0';
    free(*io_dst);
    *io_dst = nb;
}
static void sed_flush_pending(FILE *out, const char **vals, const bool *is_files, int *npend)
{
    for (int k = 0; k < *npend; k++)
    {
        if (!is_files[k])
        {
            fprintf(out, "%s\n", vals[k]);
        }
        else
        {
            FILE *rf = fopen(vals[k], "r");
            if (rf)
            {
                char rbuf[4096];
                usize nr;
                while ((nr = fread(rbuf, 1, sizeof(rbuf), rf)) > 0)
                    fwrite(rbuf, 1, nr, out);
                fclose(rf);
            }
        }
    }
    *npend = 0;
}
static void process_stream(FILE *in, FILE *out)
{
    char *cur = NULL;
    size_t cur_cap = 0;
    char *next = NULL;
    size_t next_cap = 0;
    ssize_t cur_len = getline(&cur, &cur_cap, in);
    int line_no = 0;
    char *hold = strdup("");
    while (cur_len >= 0)
    {
        ssize_t next_len = getline(&next, &next_cap, in);
        bool is_last = (next_len < 0);
        line_no++;
        if (cur_len > 0 && cur[cur_len - 1] == '\n')
            cur[--cur_len] = '\0';
        char *pat = strdup(cur);
        bool is_deleted = false;
        bool is_quit = false;
        bool has_sub = false;
        const char *pend_val[512];
        bool is_pend_file[512];
        int npend = 0;
        int steps = 0;
        for (int ci = 0; ci < ncmds__ && steps < 2000000; ci++, steps++)
        {
            struct sed_cmd *c = &cmds__[ci];
            if (c->op_ == ':')
                continue;
            if (!cmd_matches(c, line_no, is_last, pat))
            {
                if (c->op_ == '{' && c->block_end_ >= ci)
                    ci = c->block_end_;
                continue;
            }
            if (c->op_ == '{')
                continue;
            if (c->op_ == 'b' || c->op_ == 't')
            {
                if (c->op_ == 't')
                {
                    if (!has_sub)
                        continue;
                    has_sub = false;
                }
                const char *lbl = sed_str(c->pat_);
                if (lbl[0] == '\0')
                    break;
                int target = grp_label(lbl);
                if (target < 0)
                    break;
                ci = target;
                continue;
            }
            if (c->op_ == 'n')
            {
                if (!opt_quiet__)
                    fprintf(out, "%s\n", pat);
                sed_flush_pending(out, pend_val, is_pend_file, &npend);
                if (next_len < 0)
                {
                    is_deleted = true;
                    is_quit = true;
                    break;
                }
                if (next_len > 0 && next[next_len - 1] == '\n')
                    next[--next_len] = '\0';
                free(pat);
                pat = strdup(next);
                next_len = getline(&next, &next_cap, in);
                is_last = (next_len < 0);
                line_no++;
                has_sub = false;
                continue;
            }
            if (c->op_ == 'N')
            {
                if (next_len < 0)
                {
                    is_quit = true;
                    break;
                }
                if (next_len > 0 && next[next_len - 1] == '\n')
                    next[--next_len] = '\0';
                append_with_nl(&pat, next);
                next_len = getline(&next, &next_cap, in);
                is_last = (next_len < 0);
                line_no++;
                continue;
            }
            if (c->op_ == 'd')
            {
                is_deleted = true;
                break;
            }
            if (c->op_ == 'q')
            {
                is_quit = true;
                break;
            }
            if (c->op_ == 'p')
            {
                fprintf(out, "%s\n", pat);
            }
            else if (c->op_ == '=')
            {
                fprintf(out, "%d\n", line_no);
            }
            else if (c->op_ == 's')
            {
                if (do_subst(c, &pat))
                {
                    has_sub = true;
                    if (c->flag_p_)
                        fprintf(out, "%s\n", pat);
                }
            }
            else if (c->op_ == 'y')
            {
                const char *sp = sed_str(c->pat_);
                const char *dp = sed_str(c->repl_);
                usize sl = strlen(sp);
                usize dl = strlen(dp);
                for (char *q = pat; *q; q++)
                {
                    for (usize k = 0; k < sl && k < dl; k++)
                    {
                        if (*q == sp[k])
                        {
                            *q = dp[k];
                            break;
                        }
                    }
                }
            }
            else if (c->op_ == 'i')
            {
                fprintf(out, "%s\n", sed_str(c->repl_));
            }
            else if (c->op_ == 'a')
            {
                if (npend < 512)
                {
                    pend_val[npend] = sed_str(c->repl_);
                    is_pend_file[npend] = false;
                    npend++;
                }
            }
            else if (c->op_ == 'r')
            {
                const char *rfp = sed_str(c->repl_);
                if (npend < 512 && rfp[0])
                {
                    pend_val[npend] = rfp;
                    is_pend_file[npend] = true;
                    npend++;
                }
            }
            else if (c->op_ == 'w')
            {
                const char *wfp = sed_str(c->repl_);
                if (wfp[0])
                {
                    FILE *wf = fopen(wfp, "a");
                    if (wf)
                    {
                        fprintf(wf, "%s\n", pat);
                        fclose(wf);
                    }
                }
            }
            else if (c->op_ == 'c')
            {
                fprintf(out, "%s\n", sed_str(c->repl_));
                is_deleted = true;
                break;
            }
            else if (c->op_ == 'h')
            {
                free(hold);
                hold = strdup(pat);
            }
            else if (c->op_ == 'H')
            {
                append_with_nl(&hold, pat);
            }
            else if (c->op_ == 'g')
            {
                free(pat);
                pat = strdup(hold);
            }
            else if (c->op_ == 'G')
            {
                append_with_nl(&pat, hold);
            }
            else if (c->op_ == 'x')
            {
                char *tmp = pat;
                pat = hold;
                hold = tmp;
            }
        }
        if (!is_deleted && !opt_quiet__)
            fprintf(out, "%s\n", pat);
        sed_flush_pending(out, pend_val, is_pend_file, &npend);
        free(pat);
        if (is_quit)
            break;
        char *tmp = cur;
        cur = next;
        next = tmp;
        size_t tcap = cur_cap;
        cur_cap = next_cap;
        next_cap = tcap;
        cur_len = next_len;
    }
    free(cur);
    free(next);
    free(hold);
}
int main(int argc, char **argv)
{
    bool has_script = false;
    bool is_inplace = false;
    const char **files = (const char **)malloc((usize)(argc > 0 ? argc : 1) * sizeof(*files));
    if (!files)
    {
        cmd__err("sed", "out of memory");
        return 1;
    }
    int nfiles = 0;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i];
        if (is_help_flag(a))
        {
            static const char *const usage[] = {"sed [-n] [-E|-r] [-i] [-e script] [-f file] [script] [file...]"};
            static const struct cmd_opt_doc opts[] = {
                {"-n", "suppress automatic printing of pattern space"},
                {"-E, -r", "use extended regular expressions"},
                {"-i", "edit files in place"},
                {"-e <script>", "add script to commands"},
                {"-f <file>", "read script commands from file"}};
            static const struct cmd_help_spec spec = {"sed", usage, CMD_ARRAY_LEN(usage), opts, CMD_ARRAY_LEN(opts)};
            cmd__print_help(&spec);
            free(files);
            sed_free_cmds();
            return 0;
        }
        if (strcmp(a, "-n") == 0)
            opt_quiet__ = true;
        else if (strcmp(a, "-E") == 0 || strcmp(a, "-r") == 0)
            opt_ere__ = true;
        else if (strncmp(a, "-i", 2) == 0)
            is_inplace = true;
        else if (strcmp(a, "-e") == 0 && i + 1 < argc)
        {
            parse_script(argv[++i]);
            has_script = true;
        }
        else if (strcmp(a, "-f") == 0 && i + 1 < argc)
        {
            FILE *sf = fopen(argv[++i], "r");
            if (!sf)
            {
                cmd__err_errno("sed", errno, "'%s'", argv[i]);
                free(files);
                sed_free_cmds();
                return 1;
            }
            fseek(sf, 0, SEEK_END);
            long sz = ftell(sf);
            fseek(sf, 0, SEEK_SET);
            if (sz < 0)
                sz = 0;
            char *buf = (char *)malloc((usize)sz + 1);
            if (buf)
            {
                usize nr = fread(buf, 1, (usize)sz, sf);
                buf[nr] = '\0';
                parse_script(buf);
                free(buf);
            }
            fclose(sf);
            has_script = true;
        }
        else if (!has_script && a[0] != '-')
        {
            parse_script(a);
            has_script = true;
        }
        else
        {
            files[nfiles++] = a;
        }
    }
    if (!has_script)
    {
        cmd__usage_err("sed", "missing script");
        free(files);
        sed_free_cmds();
        return 1;
    }
    if (nfiles == 0)
    {
        process_stream(stdin, stdout);
        free(files);
        sed_free_cmds();
        return 0;
    }
    int ret = 0;
    for (int i = 0; i < nfiles; i++)
    {
        if (is_inplace && strcmp(files[i], "-") != 0)
        {
            FILE *in = fopen(files[i], "r");
            if (!in)
            {
                cmd__err_errno("sed", errno, "'%s'", files[i]);
                ret = 1;
                continue;
            }
            struct stat st_in;
            mode_t orig_mode = 0644;
            if (fstat(fileno(in), &st_in) == 0 && st_in.st_mode != 0)
                orig_mode = (mode_t)(st_in.st_mode & 0777U);
            char tmp_path[PATH_MAX];
            int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.sedtmp.XXXXXX", files[i]);
            if (tn < 0 || (usize)tn >= sizeof(tmp_path))
            {
                cmd__err_errno("sed", ENAMETOOLONG, "'%s'", files[i]);
                fclose(in);
                ret = 1;
                continue;
            }
            int tfd = mkstemp(tmp_path);
            if (tfd < 0)
            {
                cmd__err_errno("sed", errno, "'%s'", tmp_path);
                fclose(in);
                ret = 1;
                continue;
            }
            (void)fchmod(tfd, orig_mode);
            FILE *out = fdopen(tfd, "w");
            if (!out)
            {
                cmd__err_errno("sed", errno, "'%s'", tmp_path);
                close(tfd);
                unlink(tmp_path);
                fclose(in);
                ret = 1;
                continue;
            }
            process_stream(in, out);
            int ferr = ferror(out);
            fclose(in);
            int cerr = fclose(out);
            if (ferr || cerr != 0 || rename(tmp_path, files[i]) != 0)
            {
                cmd__err_errno("sed", errno, "'%s'", files[i]);
                unlink(tmp_path);
                ret = 1;
            }
        }
        else
        {
            FILE *in = (strcmp(files[i], "-") == 0) ? stdin : fopen(files[i], "r");
            if (!in)
            {
                cmd__err_errno("sed", errno, "'%s'", files[i]);
                ret = 1;
                continue;
            }
            process_stream(in, stdout);
            if (in != stdin)
                fclose(in);
        }
    }
    free(files);
    sed_free_cmds();
    return ret;
}

// end