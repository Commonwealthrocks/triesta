// arith.c
// last updated: 26/12/2026
#include "shell.h"
#include <ctype.h>
#include <stdlib.h>
#define ARITH_MAX_DEPTH 512
#define ARITH_I64_MIN ((i64)(1ULL << 63))
struct arith_ctx
{
    const char *p_;
    int depth_;
};
static void arith__skip(struct arith_ctx *c)
{
    while (*c->p_ == ' ' || *c->p_ == '\t' || *c->p_ == '\n' || *c->p_ == '\r')
        c->p_++;
}
static i64 arith__parse_ternary(struct arith_ctx *c);
static i64 arith__parse_primary(struct arith_ctx *c)
{
    if (c->depth_ >= ARITH_MAX_DEPTH)
        return 0;
    arith__skip(c);
    if (*c->p_ == '(')
    {
        c->p_++;
        c->depth_++;
        i64 v = arith__parse_ternary(c);
        c->depth_--;
        arith__skip(c);
        if (*c->p_ == ')')
            c->p_++;
        return v;
    }
    if (isdigit((u8)*c->p_))
    {
        char *end = NULL;
        i64 v = (i64)strtoll(c->p_, &end, 0);
        if (end && end > c->p_)
            c->p_ = end;
        return v;
    }
    if (*c->p_ == '$')
        c->p_++;
    if (isalpha((u8)*c->p_) || *c->p_ == '_')
    {
        char name[SHELL_VARNAME_MAX];
        int n = 0;
        while ((isalnum((u8)*c->p_) || *c->p_ == '_') && n < SHELL_VARNAME_MAX - 1)
            name[n++] = *c->p_++;
        name[n] = '\0';
        const char *val = getenv(name);
        return (val && val[0]) ? (i64)strtoll(val, NULL, 0) : 0;
    }
    if (isdigit((u8)*c->p_))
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
    if (c->depth_ >= ARITH_MAX_DEPTH)
        return 0;
    arith__skip(c);
    if (*c->p_ == '+' || *c->p_ == '-' || *c->p_ == '!' || *c->p_ == '~')
    {
        char op = *c->p_++;
        c->depth_++;
        i64 v = arith__parse_unary(c);
        c->depth_--;
        if (op == '+')
            return v;
        if (op == '-')
            return (i64)(0ULL - (u64)v);
        if (op == '!')
            return !v;
        return ~v;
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
            v = (i64)((u64)v * (u64)r);
        else if (op == '/')
            v = (r == 0) ? 0 : ((v == ARITH_I64_MIN && r == -1) ? ARITH_I64_MIN : (v / r));
        else
            v = (r == 0 || (v == ARITH_I64_MIN && r == -1)) ? 0 : (v % r);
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
        v = (op == '+') ? (i64)((u64)v + (u64)r) : (i64)((u64)v - (u64)r);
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
            i64 r = arith__parse_add(c);
            v = (r >= 0 && r < 64) ? (i64)((u64)v << (u32)r) : 0;
        }
        else if (c->p_[0] == '>' && c->p_[1] == '>')
        {
            c->p_ += 2;
            i64 r = arith__parse_add(c);
            v = (r >= 0 && r < 64) ? (v >> (u32)r) : ((v < 0) ? -1 : 0);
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
    if (c->depth_ >= ARITH_MAX_DEPTH)
        return 0;
    i64 v = arith__parse_lor(c);
    arith__skip(c);
    if (*c->p_ == '?')
    {
        c->p_++;
        c->depth_++;
        i64 t = arith__parse_ternary(c);
        arith__skip(c);
        if (*c->p_ == ':')
            c->p_++;
        i64 f = arith__parse_ternary(c);
        c->depth_--;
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
    c.depth_ = 0;
    return arith__parse_ternary(&c);
}

// end