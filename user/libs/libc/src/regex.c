// regex.c
// last updated: 26/12/2026
#include <ctype.h>
#include <regex.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define RX_MAX_OPS 16384U
#define RX_MAX_GROUPS 128U
#define RX_MAX_DEPTH 128
#define RX_MAX_STEPS 2000000U
enum rx_op_kind
{
    _rx_lit = 0,
    _rx_any,
    _rx_class,
    _rx_bol,
    _rx_eol,
    _rx_split,
    _rx_jmp,
    _rx_save,
    _rx_match
};
struct rx_inst
{
    enum rx_op_kind op_;
    unsigned char ch_;
    bool is_neg_;
    uint16_t group_slot_;
    uint32_t target1_;
    uint32_t target2_;
    uint32_t cset_idx_;
};
struct rx_prog
{
    struct rx_inst *code_;
    uint32_t code_len_;
    uint32_t code_cap_;
    uint8_t (*csets_)[32];
    uint32_t cset_len_;
    uint32_t cset_cap_;
    size_t nsub_;
    int cflags_;
};
struct rx_parser
{
    const char *pat_;
    size_t pos_;
    size_t len_;
    int cflags_;
    int depth_;
    int err_;
    struct rx_prog *prog_;
};
static unsigned char rx_lower(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
}
static int rx_emit(struct rx_parser *ps, struct rx_inst ins)
{
    struct rx_prog *pr = ps->prog_;
    if (pr->code_len_ >= RX_MAX_OPS)
    {
        ps->err_ = REG_ESPACE;
        return -1;
    }
    if (pr->code_len_ >= pr->code_cap_)
    {
        uint32_t ncap = pr->code_cap_ ? (pr->code_cap_ * 2U) : 64U;
        if (ncap > RX_MAX_OPS)
            ncap = RX_MAX_OPS;
        struct rx_inst *nc = (struct rx_inst *)realloc(pr->code_, (size_t)ncap * sizeof(struct rx_inst));
        if (!nc)
        {
            ps->err_ = REG_ESPACE;
            return -1;
        }
        pr->code_ = nc;
        pr->code_cap_ = ncap;
    }
    int idx = (int)pr->code_len_;
    pr->code_[pr->code_len_++] = ins;
    return idx;
}
static int rx_alloc_cset(struct rx_parser *ps)
{
    struct rx_prog *pr = ps->prog_;
    if (pr->cset_len_ >= 1024U)
    {
        ps->err_ = REG_ESPACE;
        return -1;
    }
    if (pr->cset_len_ >= pr->cset_cap_)
    {
        uint32_t ncap = pr->cset_cap_ ? (pr->cset_cap_ * 2U) : 8U;
        uint8_t (*nc)[32] = (uint8_t (*)[32])realloc(pr->csets_, (size_t)ncap * 32U);
        if (!nc)
        {
            ps->err_ = REG_ESPACE;
            return -1;
        }
        pr->csets_ = nc;
        pr->cset_cap_ = ncap;
    }
    int idx = (int)pr->cset_len_++;
    memset(pr->csets_[idx], 0, 32U);
    return idx;
}
static void rx_cset_set(uint8_t bits[32], unsigned char c, bool is_icase)
{
    bits[c >> 3] |= (uint8_t)(1U << (c & 7U));
    if (is_icase)
    {
        unsigned char lo = rx_lower(c);
        unsigned char hi = (lo >= 'a' && lo <= 'z') ? (unsigned char)(lo - 32) : lo;
        bits[lo >> 3] |= (uint8_t)(1U << (lo & 7U));
        bits[hi >> 3] |= (uint8_t)(1U << (hi & 7U));
    }
}
static bool is_rx_cset_hit(const uint8_t bits[32], unsigned char c)
{
    return (bits[c >> 3] & (uint8_t)(1U << (c & 7U))) != 0;
}
static bool rx_parse_posix_class(struct rx_parser *ps, uint8_t bits[32])
{
    size_t start = ps->pos_ + 2U;
    size_t i = start;
    while (i + 1U < ps->len_ && !(ps->pat_[i] == ':' && ps->pat_[i + 1U] == ']'))
        i++;
    if (i + 1U >= ps->len_)
        return false;
    size_t nlen = i - start;
    const char *nm = ps->pat_ + start;
    bool is_ic = (ps->cflags_ & REG_ICASE) != 0;
    for (int c = 0; c < 256; c++)
    {
        bool is_ok = false;
        if (nlen == 5 && memcmp(nm, "alnum", 5) == 0)
            is_ok = isalnum(c) != 0;
        else if (nlen == 5 && memcmp(nm, "alpha", 5) == 0)
            is_ok = isalpha(c) != 0;
        else if (nlen == 5 && memcmp(nm, "blank", 5) == 0)
            is_ok = (c == ' ' || c == '\t');
        else if (nlen == 5 && memcmp(nm, "cntrl", 5) == 0)
            is_ok = iscntrl(c) != 0;
        else if (nlen == 5 && memcmp(nm, "digit", 5) == 0)
            is_ok = isdigit(c) != 0;
        else if (nlen == 5 && memcmp(nm, "graph", 5) == 0)
            is_ok = isgraph(c) != 0;
        else if (nlen == 5 && memcmp(nm, "lower", 5) == 0)
            is_ok = islower(c) != 0;
        else if (nlen == 5 && memcmp(nm, "print", 5) == 0)
            is_ok = isprint(c) != 0;
        else if (nlen == 5 && memcmp(nm, "punct", 5) == 0)
            is_ok = ispunct(c) != 0;
        else if (nlen == 5 && memcmp(nm, "space", 5) == 0)
            is_ok = isspace(c) != 0;
        else if (nlen == 5 && memcmp(nm, "upper", 5) == 0)
            is_ok = isupper(c) != 0;
        else if (nlen == 6 && memcmp(nm, "xdigit", 6) == 0)
            is_ok = isxdigit(c) != 0;
        if (is_ok)
            rx_cset_set(bits, (unsigned char)c, is_ic);
    }
    ps->pos_ = i + 2U;
    return true;
}
static int rx_parse_alt(struct rx_parser *ps);
static int rx_parse_class(struct rx_parser *ps)
{
    ps->pos_++;
    bool is_neg = false;
    if (ps->pos_ < ps->len_ && ps->pat_[ps->pos_] == '^')
    {
        is_neg = true;
        ps->pos_++;
    }
    int cidx = rx_alloc_cset(ps);
    if (cidx < 0)
        return -1;
    uint8_t *bits = ps->prog_->csets_[cidx];
    bool is_ic = (ps->cflags_ & REG_ICASE) != 0;
    bool is_first = true;
    while (ps->pos_ < ps->len_)
    {
        if (!is_first && ps->pat_[ps->pos_] == ']')
        {
            ps->pos_++;
            struct rx_inst ins;
            memset(&ins, 0, sizeof(ins));
            ins.op_ = _rx_class;
            ins.is_neg_ = is_neg;
            ins.cset_idx_ = (uint32_t)cidx;
            return rx_emit(ps, ins);
        }
        is_first = false;
        if (ps->pat_[ps->pos_] == '[' && ps->pos_ + 1U < ps->len_ && ps->pat_[ps->pos_ + 1U] == ':')
        {
            if (rx_parse_posix_class(ps, bits))
                continue;
        }
        unsigned char c1 = (unsigned char)ps->pat_[ps->pos_++];
        if (c1 == '\\' && ps->pos_ < ps->len_)
            c1 = (unsigned char)ps->pat_[ps->pos_++];
        if (ps->pos_ + 1U < ps->len_ && ps->pat_[ps->pos_] == '-' && ps->pat_[ps->pos_ + 1U] != ']')
        {
            ps->pos_++;
            unsigned char c2 = (unsigned char)ps->pat_[ps->pos_++];
            if (c2 == '\\' && ps->pos_ < ps->len_)
                c2 = (unsigned char)ps->pat_[ps->pos_++];
            if (c2 < c1)
            {
                ps->err_ = REG_ERANGE;
                return -1;
            }
            for (int c = (int)c1; c <= (int)c2; c++)
                rx_cset_set(bits, (unsigned char)c, is_ic);
        }
        else
        {
            rx_cset_set(bits, c1, is_ic);
        }
    }
    ps->err_ = REG_EBRACK;
    return -1;
}
static int rx_clone_slice(struct rx_parser *ps, uint32_t start, uint32_t end)
{
    uint32_t len = end - start;
    uint32_t base = ps->prog_->code_len_;
    if (base + len >= RX_MAX_OPS)
    {
        ps->err_ = REG_ESPACE;
        return -1;
    }
    int32_t delta = (int32_t)base - (int32_t)start;
    for (uint32_t i = 0; i < len; i++)
    {
        struct rx_inst ins = ps->prog_->code_[start + i];
        if (ins.op_ == _rx_jmp || ins.op_ == _rx_split)
        {
            ins.target1_ = (uint32_t)((int32_t)ins.target1_ + delta);
            if (ins.op_ == _rx_split)
                ins.target2_ = (uint32_t)((int32_t)ins.target2_ + delta);
        }
        if (rx_emit(ps, ins) < 0)
            return -1;
    }
    return (int)base;
}
static int rx_parse_atom(struct rx_parser *ps, uint32_t *out_start)
{
    bool is_ere = (ps->cflags_ & REG_EXTENDED) != 0;
    *out_start = ps->prog_->code_len_;
    if (ps->pos_ >= ps->len_)
        return 0;
    char c = ps->pat_[ps->pos_];
    if (c == '^')
    {
        ps->pos_++;
        struct rx_inst ins = {_rx_bol, 0, false, 0, 0, 0, 0};
        return (rx_emit(ps, ins) < 0) ? -1 : 1;
    }
    if (c == '$')
    {
        ps->pos_++;
        struct rx_inst ins = {_rx_eol, 0, false, 0, 0, 0, 0};
        return (rx_emit(ps, ins) < 0) ? -1 : 1;
    }
    if (c == '.')
    {
        ps->pos_++;
        struct rx_inst ins = {_rx_any, 0, false, 0, 0, 0, 0};
        return (rx_emit(ps, ins) < 0) ? -1 : 1;
    }
    if (c == '[')
        return (rx_parse_class(ps) < 0) ? -1 : 1;
    if ((is_ere && c == '(') || (!is_ere && c == '\\' && ps->pos_ + 1U < ps->len_ && ps->pat_[ps->pos_ + 1U] == '('))
    {
        if (ps->depth_ >= RX_MAX_DEPTH)
        {
            ps->err_ = REG_EPAREN;
            return -1;
        }
        ps->pos_ += is_ere ? 1U : 2U;
        ps->depth_++;
        size_t gidx = ++ps->prog_->nsub_;
        bool is_save = (gidx < RX_MAX_GROUPS);
        if (is_save)
        {
            struct rx_inst s_open = {_rx_save, 0, false, (uint16_t)(gidx * 2U), 0, 0, 0};
            if (rx_emit(ps, s_open) < 0)
                return -1;
        }
        if (rx_parse_alt(ps) < 0)
            return -1;
        ps->depth_--;
        if (is_ere)
        {
            if (ps->pos_ >= ps->len_ || ps->pat_[ps->pos_] != ')')
            {
                ps->err_ = REG_EPAREN;
                return -1;
            }
            ps->pos_++;
        }
        else
        {
            if (ps->pos_ + 1U >= ps->len_ || ps->pat_[ps->pos_] != '\\' || ps->pat_[ps->pos_ + 1U] != ')')
            {
                ps->err_ = REG_EPAREN;
                return -1;
            }
            ps->pos_ += 2U;
        }
        if (is_save)
        {
            struct rx_inst s_close = {_rx_save, 0, false, (uint16_t)(gidx * 2U + 1U), 0, 0, 0};
            if (rx_emit(ps, s_close) < 0)
                return -1;
        }
        return 1;
    }
    if (c == '\\')
    {
        if (ps->pos_ + 1U >= ps->len_)
        {
            ps->err_ = REG_EESCAPE;
            return -1;
        }
        ps->pos_++;
        unsigned char ec = (unsigned char)ps->pat_[ps->pos_++];
        struct rx_inst ins = {_rx_lit, ec, false, 0, 0, 0, 0};
        return (rx_emit(ps, ins) < 0) ? -1 : 1;
    }
    ps->pos_++;
    struct rx_inst ins = {_rx_lit, (unsigned char)c, false, 0, 0, 0, 0};
    return (rx_emit(ps, ins) < 0) ? -1 : 1;
}
static int rx_parse_piece(struct rx_parser *ps)
{
    bool is_ere = (ps->cflags_ & REG_EXTENDED) != 0;
    uint32_t atom_start = 0;
    int ar = rx_parse_atom(ps, &atom_start);
    if (ar <= 0)
        return ar;
    uint32_t atom_end = ps->prog_->code_len_;
    if (ps->pos_ >= ps->len_)
        return 1;
    char q = ps->pat_[ps->pos_];
    bool is_bs_q = (!is_ere && q == '\\' && ps->pos_ + 1U < ps->len_ &&
                    (ps->pat_[ps->pos_ + 1U] == '+' || ps->pat_[ps->pos_ + 1U] == '?' || ps->pat_[ps->pos_ + 1U] == '{'));
    if (q == '*' || (is_ere && (q == '+' || q == '?' || q == '{')) || is_bs_q)
    {
        char kind = is_bs_q ? ps->pat_[ps->pos_ + 1U] : q;
        ps->pos_ += is_bs_q ? 2U : 1U;
        if (kind == '*')
        {
            uint32_t len = atom_end - atom_start;
            if (ps->prog_->code_len_ + 2U >= RX_MAX_OPS)
            {
                ps->err_ = REG_ESPACE;
                return -1;
            }
            struct rx_inst dummy = {_rx_jmp, 0, false, 0, 0, 0, 0};
            if (rx_emit(ps, dummy) < 0)
                return -1;
            for (uint32_t i = len; i > 0; i--)
            {
                struct rx_inst ins = ps->prog_->code_[atom_start + i - 1U];
                if (ins.op_ == _rx_jmp || ins.op_ == _rx_split)
                {
                    ins.target1_++;
                    if (ins.op_ == _rx_split)
                        ins.target2_++;
                }
                ps->prog_->code_[atom_start + i] = ins;
            }
            struct rx_inst sp = {_rx_split, 0, false, 0, atom_start + 1U, atom_end + 2U, 0};
            ps->prog_->code_[atom_start] = sp;
            struct rx_inst jp = {_rx_jmp, 0, false, 0, atom_start, 0, 0};
            if (rx_emit(ps, jp) < 0)
                return -1;
        }
        else if (kind == '+')
        {
            struct rx_inst sp = {_rx_split, 0, false, 0, atom_start, atom_end + 1U, 0};
            if (rx_emit(ps, sp) < 0)
                return -1;
        }
        else if (kind == '?')
        {
            uint32_t len = atom_end - atom_start;
            if (ps->prog_->code_len_ + 1U >= RX_MAX_OPS)
            {
                ps->err_ = REG_ESPACE;
                return -1;
            }
            struct rx_inst dummy = {_rx_jmp, 0, false, 0, 0, 0, 0};
            if (rx_emit(ps, dummy) < 0)
                return -1;
            for (uint32_t i = len; i > 0; i--)
            {
                struct rx_inst ins = ps->prog_->code_[atom_start + i - 1U];
                if (ins.op_ == _rx_jmp || ins.op_ == _rx_split)
                {
                    ins.target1_++;
                    if (ins.op_ == _rx_split)
                        ins.target2_++;
                }
                ps->prog_->code_[atom_start + i] = ins;
            }
            struct rx_inst sp = {_rx_split, 0, false, 0, atom_start + 1U, atom_end + 1U, 0};
            ps->prog_->code_[atom_start] = sp;
        }
        else if (kind == '{')
        {
            uint32_t min_v = 0;
            uint32_t max_v = 0;
            bool has_max = false;
            bool is_unbounded = false;
            if (ps->pos_ >= ps->len_ || !isdigit((unsigned char)ps->pat_[ps->pos_]))
            {
                ps->err_ = REG_BADBR;
                return -1;
            }
            while (ps->pos_ < ps->len_ && isdigit((unsigned char)ps->pat_[ps->pos_]))
            {
                min_v = min_v * 10U + (uint32_t)(ps->pat_[ps->pos_++] - '0');
                if (min_v > 255U)
                {
                    ps->err_ = REG_BADBR;
                    return -1;
                }
            }
            max_v = min_v;
            if (ps->pos_ < ps->len_ && ps->pat_[ps->pos_] == ',')
            {
                ps->pos_++;
                if (ps->pos_ < ps->len_ && isdigit((unsigned char)ps->pat_[ps->pos_]))
                {
                    max_v = 0;
                    has_max = true;
                    while (ps->pos_ < ps->len_ && isdigit((unsigned char)ps->pat_[ps->pos_]))
                    {
                        max_v = max_v * 10U + (uint32_t)(ps->pat_[ps->pos_++] - '0');
                        if (max_v > 255U)
                        {
                            ps->err_ = REG_BADBR;
                            return -1;
                        }
                    }
                    if (max_v < min_v)
                    {
                        ps->err_ = REG_BADBR;
                        return -1;
                    }
                }
                else
                {
                    is_unbounded = true;
                }
            }
            if (is_ere)
            {
                if (ps->pos_ >= ps->len_ || ps->pat_[ps->pos_] != '}')
                {
                    ps->err_ = REG_EBRACE;
                    return -1;
                }
                ps->pos_++;
            }
            else
            {
                if (ps->pos_ + 1U >= ps->len_ || ps->pat_[ps->pos_] != '\\' || ps->pat_[ps->pos_ + 1U] != '}')
                {
                    ps->err_ = REG_EBRACE;
                    return -1;
                }
                ps->pos_ += 2U;
            }
            if (min_v == 0 && !has_max && !is_unbounded)
            {
                ps->prog_->code_len_ = atom_start;
                return 1;
            }
            uint32_t req_copies = (min_v > 0) ? (min_v - 1U) : 0U;
            for (uint32_t r = 0; r < req_copies; r++)
            {
                if (rx_clone_slice(ps, atom_start, atom_end) < 0)
                    return -1;
            }
            if (min_v == 0)
            {
                uint32_t cur_end = ps->prog_->code_len_;
                uint32_t len = cur_end - atom_start;
                struct rx_inst dummy = {_rx_jmp, 0, false, 0, 0, 0, 0};
                if (rx_emit(ps, dummy) < 0)
                    return -1;
                for (uint32_t i = len; i > 0; i--)
                {
                    struct rx_inst ins = ps->prog_->code_[atom_start + i - 1U];
                    if (ins.op_ == _rx_jmp || ins.op_ == _rx_split)
                    {
                        ins.target1_++;
                        if (ins.op_ == _rx_split)
                            ins.target2_++;
                    }
                    ps->prog_->code_[atom_start + i] = ins;
                }
                uint32_t tail_after = is_unbounded ? (cur_end + 2U) : (cur_end + 1U);
                struct rx_inst sp = {_rx_split, 0, false, 0, atom_start + 1U, tail_after, 0};
                ps->prog_->code_[atom_start] = sp;
                if (is_unbounded)
                {
                    struct rx_inst jp = {_rx_jmp, 0, false, 0, atom_start, 0, 0};
                    if (rx_emit(ps, jp) < 0)
                        return -1;
                }
                else if (max_v > 1U)
                {
                    for (uint32_t k = 1U; k < max_v; k++)
                    {
                        int sp_idx = rx_emit(ps, dummy);
                        if (sp_idx < 0)
                            return -1;
                        if (rx_clone_slice(ps, atom_start + 1U, cur_end + 1U) < 0)
                            return -1;
                        ps->prog_->code_[sp_idx].op_ = _rx_split;
                        ps->prog_->code_[sp_idx].target1_ = (uint32_t)sp_idx + 1U;
                        ps->prog_->code_[sp_idx].target2_ = ps->prog_->code_len_;
                    }
                }
            }
            else if (is_unbounded)
            {
                int sp_idx = rx_emit(ps, (struct rx_inst){_rx_split, 0, false, 0, 0, 0, 0});
                if (sp_idx < 0)
                    return -1;
                if (rx_clone_slice(ps, atom_start, atom_end) < 0)
                    return -1;
                struct rx_inst jp = {_rx_jmp, 0, false, 0, (uint32_t)sp_idx, 0, 0};
                if (rx_emit(ps, jp) < 0)
                    return -1;
                ps->prog_->code_[sp_idx].target1_ = (uint32_t)sp_idx + 1U;
                ps->prog_->code_[sp_idx].target2_ = ps->prog_->code_len_;
            }
            else if (max_v > min_v)
            {
                for (uint32_t k = min_v; k < max_v; k++)
                {
                    int sp_idx = rx_emit(ps, (struct rx_inst){_rx_split, 0, false, 0, 0, 0, 0});
                    if (sp_idx < 0)
                        return -1;
                    if (rx_clone_slice(ps, atom_start, atom_end) < 0)
                        return -1;
                    ps->prog_->code_[sp_idx].target1_ = (uint32_t)sp_idx + 1U;
                    ps->prog_->code_[sp_idx].target2_ = ps->prog_->code_len_;
                }
            }
        }
    }
    return 1;
}
static int rx_parse_branch(struct rx_parser *ps)
{
    bool is_ere = (ps->cflags_ & REG_EXTENDED) != 0;
    while (ps->pos_ < ps->len_)
    {
        char c = ps->pat_[ps->pos_];
        if (is_ere && (c == '|' || c == ')'))
            break;
        if (!is_ere && c == '\\' && ps->pos_ + 1U < ps->len_ &&
            (ps->pat_[ps->pos_ + 1U] == '|' || ps->pat_[ps->pos_ + 1U] == ')'))
            break;
        if (rx_parse_piece(ps) < 0)
            return -1;
    }
    return 0;
}
static int rx_parse_alt(struct rx_parser *ps)
{
    bool is_ere = (ps->cflags_ & REG_EXTENDED) != 0;
    uint32_t br_start = ps->prog_->code_len_;
    if (rx_parse_branch(ps) < 0)
        return -1;
    while (ps->pos_ < ps->len_)
    {
        bool is_bar = (is_ere && ps->pat_[ps->pos_] == '|') ||
                      (!is_ere && ps->pat_[ps->pos_] == '\\' && ps->pos_ + 1U < ps->len_ && ps->pat_[ps->pos_ + 1U] == '|');
        if (!is_bar)
            break;
        ps->pos_ += is_ere ? 1U : 2U;
        uint32_t br_end = ps->prog_->code_len_;
        uint32_t len = br_end - br_start;
        struct rx_inst dummy = {_rx_jmp, 0, false, 0, 0, 0, 0};
        if (rx_emit(ps, dummy) < 0)
            return -1;
        for (uint32_t i = len; i > 0; i--)
        {
            struct rx_inst ins = ps->prog_->code_[br_start + i - 1U];
            if (ins.op_ == _rx_jmp || ins.op_ == _rx_split)
            {
                ins.target1_++;
                if (ins.op_ == _rx_split)
                    ins.target2_++;
            }
            ps->prog_->code_[br_start + i] = ins;
        }
        int jmp_idx = rx_emit(ps, dummy);
        if (jmp_idx < 0)
            return -1;
        uint32_t rhs_start = ps->prog_->code_len_;
        ps->prog_->code_[br_start].op_ = _rx_split;
        ps->prog_->code_[br_start].target1_ = br_start + 1U;
        ps->prog_->code_[br_start].target2_ = rhs_start;
        if (rx_parse_branch(ps) < 0)
            return -1;
        ps->prog_->code_[jmp_idx].op_ = _rx_jmp;
        ps->prog_->code_[jmp_idx].target1_ = ps->prog_->code_len_;
    }
    return 0;
}
#define RX_MAX_VM_DEPTH 512
struct rx_exec_ctx
{
    const struct rx_prog *prog_;
    const char *str_;
    size_t start_off_;
    size_t end_off_;
    int eflags_;
    uint32_t steps_;
    size_t nsave_;
    regoff_t *backup_pool_;
    uint32_t visit_pc_[RX_MAX_VM_DEPTH];
    size_t visit_sp_[RX_MAX_VM_DEPTH];
    regoff_t saved_[RX_MAX_GROUPS * 2U];
};
static bool rx_run_vm(struct rx_exec_ctx *ctx, uint32_t pc, size_t sp, int depth)
{
    if (depth >= RX_MAX_VM_DEPTH || ++ctx->steps_ > RX_MAX_STEPS)
        return false;
    bool is_ic = (ctx->prog_->cflags_ & REG_ICASE) != 0;
    bool is_nl = (ctx->prog_->cflags_ & REG_NEWLINE) != 0;
    while (pc < ctx->prog_->code_len_)
    {
        if (++ctx->steps_ > RX_MAX_STEPS)
            return false;
        const struct rx_inst *ins = &ctx->prog_->code_[pc];
        switch (ins->op_)
        {
        case _rx_match:
            return true;
        case _rx_lit:
            if (sp >= ctx->end_off_)
                return false;
            if (is_ic)
            {
                if (rx_lower((unsigned char)ctx->str_[sp]) != rx_lower(ins->ch_))
                    return false;
            }
            else if ((unsigned char)ctx->str_[sp] != ins->ch_)
            {
                return false;
            }
            sp++;
            pc++;
            break;
        case _rx_any:
            if (sp >= ctx->end_off_)
                return false;
            if (is_nl && ctx->str_[sp] == '\n')
                return false;
            sp++;
            pc++;
            break;
        case _rx_class:
            if (sp >= ctx->end_off_)
                return false;
            if (is_nl && ins->is_neg_ && ctx->str_[sp] == '\n')
                return false;
            {
                bool hit = is_rx_cset_hit(ctx->prog_->csets_[ins->cset_idx_], (unsigned char)ctx->str_[sp]);
                if (ins->is_neg_)
                    hit = !hit;
                if (!hit)
                    return false;
            }
            sp++;
            pc++;
            break;
        case _rx_bol:
            if (sp == ctx->start_off_)
            {
                if (ctx->eflags_ & REG_NOTBOL)
                    return false;
            }
            else if (!(is_nl && ctx->str_[sp - 1U] == '\n'))
            {
                return false;
            }
            pc++;
            break;
        case _rx_eol:
            if (sp == ctx->end_off_)
            {
                if (ctx->eflags_ & REG_NOTEOL)
                    return false;
            }
            else if (!(is_nl && ctx->str_[sp] == '\n'))
            {
                return false;
            }
            pc++;
            break;
        case _rx_jmp:
            pc = ins->target1_;
            break;
        case _rx_split:
        {
            bool is_loop = false;
            for (int d = 0; d < depth; d++)
            {
                if (ctx->visit_pc_[d] == pc && ctx->visit_sp_[d] == sp)
                {
                    is_loop = true;
                    break;
                }
            }
            if (is_loop)
            {
                pc = ins->target2_;
                break;
            }
            ctx->visit_pc_[depth] = pc;
            ctx->visit_sp_[depth] = sp;
            regoff_t *backup = ctx->backup_pool_ + (size_t)depth * ctx->nsave_;
            memcpy(backup, ctx->saved_, ctx->nsave_ * sizeof(regoff_t));
            if (rx_run_vm(ctx, ins->target1_, sp, depth + 1))
                return true;
            memcpy(ctx->saved_, backup, ctx->nsave_ * sizeof(regoff_t));
            pc = ins->target2_;
            break;
        }
        case _rx_save:
            if (ins->group_slot_ < RX_MAX_GROUPS * 2U)
                ctx->saved_[ins->group_slot_] = (regoff_t)sp;
            pc++;
            break;
        }
    }
    return false;
}
int regcomp(regex_t *preg, const char *pattern, int cflags)
{
    if (!preg || !pattern)
        return REG_BADPAT;
    memset(preg, 0, sizeof(*preg));
    struct rx_prog *pr = (struct rx_prog *)calloc(1U, sizeof(struct rx_prog));
    if (!pr)
        return REG_ESPACE;
    pr->cflags_ = cflags;
    struct rx_parser ps;
    memset(&ps, 0, sizeof(ps));
    ps.pat_ = pattern;
    ps.len_ = strlen(pattern);
    ps.cflags_ = cflags;
    ps.prog_ = pr;
    struct rx_inst s0 = {_rx_save, 0, false, 0, 0, 0, 0};
    if (rx_emit(&ps, s0) < 0 || rx_parse_alt(&ps) < 0)
    {
        int err = ps.err_ ? ps.err_ : REG_BADPAT;
        free(pr->code_);
        free(pr->csets_);
        free(pr);
        return err;
    }
    if (ps.pos_ != ps.len_)
    {
        free(pr->code_);
        free(pr->csets_);
        free(pr);
        return REG_EPAREN;
    }
    struct rx_inst s1 = {_rx_save, 0, false, 1, 0, 0, 0};
    struct rx_inst mt = {_rx_match, 0, false, 0, 0, 0, 0};
    if (rx_emit(&ps, s1) < 0 || rx_emit(&ps, mt) < 0)
    {
        free(pr->code_);
        free(pr->csets_);
        free(pr);
        return REG_ESPACE;
    }
    preg->re_nsub = pr->nsub_;
    preg->re_cflags = cflags;
    preg->re_impl = pr;
    return 0;
}
int regexec(const regex_t *preg, const char *string, size_t nmatch, regmatch_t pmatch[], int eflags)
{
    if (!preg || !preg->re_impl || !string)
        return REG_NOMATCH;
    const struct rx_prog *pr = (const struct rx_prog *)preg->re_impl;
    size_t start_off = 0;
    size_t end_off = 0;
    if ((eflags & REG_STARTEND) && pmatch)
    {
        if (pmatch[0].rm_so < 0 || pmatch[0].rm_eo < pmatch[0].rm_so)
            return REG_NOMATCH;
        start_off = (size_t)pmatch[0].rm_so;
        end_off = (size_t)pmatch[0].rm_eo;
    }
    else
    {
        end_off = strlen(string);
    }
    size_t nsave = (pr->nsub_ + 1U) * 2U;
    if (nsave > RX_MAX_GROUPS * 2U)
        nsave = RX_MAX_GROUPS * 2U;
    struct rx_exec_ctx *ctx = (struct rx_exec_ctx *)malloc(sizeof(*ctx));
    regoff_t *pool = (regoff_t *)malloc((size_t)RX_MAX_VM_DEPTH * nsave * sizeof(regoff_t));
    if (!ctx || !pool)
    {
        free(ctx);
        free(pool);
        return REG_ESPACE;
    }
    ctx->prog_ = pr;
    ctx->str_ = string;
    ctx->start_off_ = start_off;
    ctx->end_off_ = end_off;
    ctx->eflags_ = eflags;
    ctx->steps_ = 0;
    ctx->nsave_ = nsave;
    ctx->backup_pool_ = pool;
    for (size_t sp = start_off; sp <= end_off; sp++)
    {
        if (ctx->steps_ >= RX_MAX_STEPS)
            break;
        for (size_t i = 0; i < nsave; i++)
            ctx->saved_[i] = -1;
        if (rx_run_vm(ctx, 0U, sp, 0))
        {
            if (!(pr->cflags_ & REG_NOSUB) && pmatch && nmatch > 0)
            {
                for (size_t i = 0; i < nmatch; i++)
                {
                    if (i * 2U + 1U < nsave)
                    {
                        pmatch[i].rm_so = ctx->saved_[i * 2U];
                        pmatch[i].rm_eo = ctx->saved_[i * 2U + 1U];
                    }
                    else
                    {
                        pmatch[i].rm_so = -1;
                        pmatch[i].rm_eo = -1;
                    }
                }
            }
            free(pool);
            free(ctx);
            return 0;
        }
    }
    free(pool);
    free(ctx);
    return REG_NOMATCH;
}
size_t regerror(int errcode, const regex_t *preg, char *errbuf, size_t errbuf_size)
{
    (void)preg;
    const char *msg = "regex error";
    switch (errcode)
    {
    case 0:
        msg = "success";
        break;
    case REG_NOMATCH:
        msg = "no match";
        break;
    case REG_BADPAT:
        msg = "invalid regular expression";
        break;
    case REG_EBRACK:
        msg = "unmatched bracket";
        break;
    case REG_EPAREN:
        msg = "unmatched parenthesis";
        break;
    case REG_EBRACE:
        msg = "unmatched brace";
        break;
    case REG_BADBR:
        msg = "invalid repetition count";
        break;
    case REG_ERANGE:
        msg = "invalid character range";
        break;
    case REG_ESPACE:
        msg = "out of memory";
        break;
    case REG_EESCAPE:
        msg = "trailing backslash";
        break;
    default:
        break;
    }
    size_t need = strlen(msg) + 1U;
    if (errbuf && errbuf_size > 0)
    {
        size_t copy = (need < errbuf_size) ? (need - 1U) : (errbuf_size - 1U);
        memcpy(errbuf, msg, copy);
        errbuf[copy] = '\0';
    }
    return need;
}
void regfree(regex_t *preg)
{
    if (!preg || !preg->re_impl)
        return;
    struct rx_prog *pr = (struct rx_prog *)preg->re_impl;
    free(pr->code_);
    free(pr->csets_);
    free(pr);
    preg->re_impl = NULL;
    preg->re_nsub = 0;
}

// end