// tin_path.c
// last updated: 20/11/2026
#include <triesta/path.h>
static bool is_alpha(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
static bool has_nul(const char *s, usize len)
{
    for (usize i = 0; i < len; i++)
    {
        if (s[i] == '\0')
            return true;
    }
    return false;
}
static bool is_sep(char c, u32 flags)
{
    if (c == '/')
        return true;
    if (!(flags & TIN_PATH_RAW) && c == '\\')
        return true;
    return false;
}
bool tin_path_is_abs(const char *in, usize in_len, u32 flags)
{
    if (!in || in_len == 0 || has_nul(in, in_len))
        return false;
    if (is_sep(in[0], flags))
        return true;
    if (!(flags & TIN_PATH_RAW) && in_len >= 2 && is_alpha(in[0]) && in[1] == ':')
        return (in_len == 2) || is_sep(in[2], flags);
    return false;
}
#define TIN_PATH_MAX_SEGS 128
struct seg_slice
{
    const char *ptr_;
    usize len_;
};
static int feed_path_segs(const char *s, usize len, u32 flags, bool *io_abs, struct seg_slice *segs, usize *io_n, usize *io_dotdot_prefix)
{
    usize pos = 0;
    if (!(flags & TIN_PATH_RAW) && len >= 2 && is_alpha(s[0]) && s[1] == ':')
    {
        if (len == 2 || is_sep(s[2], flags))
        {
            *io_abs = true;
            *io_n = 0;
            *io_dotdot_prefix = 0;
            pos = 2;
        }
    }
    if (pos < len && is_sep(s[pos], flags))
    {
        *io_abs = true;
        *io_n = 0;
        *io_dotdot_prefix = 0;
        while (pos < len && is_sep(s[pos], flags))
            pos++;
    }
    while (pos < len)
    {
        while (pos < len && is_sep(s[pos], flags))
            pos++;
        if (pos >= len)
            break;
        usize start = pos;
        while (pos < len && !is_sep(s[pos], flags))
            pos++;
        usize slen = pos - start;
        if (slen == 1 && s[start] == '.')
            continue;
        if (slen == 2 && s[start] == '.' && s[start + 1] == '.')
        {
            if (*io_n > *io_dotdot_prefix)
                (*io_n)--;
            else if (!(*io_abs))
            {
                if (*io_n >= TIN_PATH_MAX_SEGS)
                    return -err_nametoolong;
                segs[*io_n].ptr_ = "..";
                segs[*io_n].len_ = 2;
                (*io_n)++;
                (*io_dotdot_prefix)++;
            }
            continue;
        }
        if (*io_n >= TIN_PATH_MAX_SEGS)
            return -err_nametoolong;
        segs[*io_n].ptr_ = s + start;
        segs[*io_n].len_ = slen;
        (*io_n)++;
    }
    return 0;
}
tin_status tin_path_resolve(const char *in, usize in_len, const tin_path_ctx *ctx, char *out, usize out_cap, usize *out_len)
{
    if (!in || !out)
        return -err_fault;
    if (out_cap < 2)
        return -err_range;
    if (has_nul(in, in_len))
        return -err_inval;
    u32 flags = 0;
    if (ctx)
    {
        if (ctx->size_ != sizeof(*ctx))
            return -err_inval;
        flags = ctx->flags_;
        if (ctx->cwd_len_ > 0)
        {
            if (!ctx->cwd_)
                return -err_fault;
            if (has_nul(ctx->cwd_, ctx->cwd_len_))
                return -err_inval;
        }
    }
    struct seg_slice segs[TIN_PATH_MAX_SEGS];
    usize n = 0;
    usize dd_pref = 0;
    bool is_abs = false;
    if (ctx && ctx->cwd_ && ctx->cwd_len_ > 0 && !tin_path_is_abs(in, in_len, flags))
    {
        int rc = feed_path_segs(ctx->cwd_, ctx->cwd_len_, flags, &is_abs, segs, &n, &dd_pref);
        if (rc != 0)
            return rc;
    }
    int rc = feed_path_segs(in, in_len, flags, &is_abs, segs, &n, &dd_pref);
    if (rc != 0)
        return rc;
    usize needed = 0;
    if (is_abs)
    {
        if (n == 0)
            needed = 1;
        else
        {
            for (usize i = 0; i < n; i++)
                needed += 1 + segs[i].len_;
        }
    }
    else
    {
        if (n == 0)
            needed = 1;
        else
        {
            for (usize i = 0; i < n; i++)
                needed += (i > 0 ? 1 : 0) + segs[i].len_;
        }
    }
    if (needed + 1 > out_cap)
        return -err_range;
    usize o = 0;
    if (is_abs)
    {
        if (n == 0)
            out[o++] = '/';
        else
        {
            for (usize i = 0; i < n; i++)
            {
                out[o++] = '/';
                for (usize j = 0; j < segs[i].len_; j++)
                    out[o++] = segs[i].ptr_[j];
            }
        }
    }
    else
    {
        if (n == 0)
            out[o++] = '.';
        else
        {
            for (usize i = 0; i < n; i++)
            {
                if (i > 0)
                    out[o++] = '/';
                for (usize j = 0; j < segs[i].len_; j++)
                    out[o++] = segs[i].ptr_[j];
            }
        }
    }
    out[o] = '\0';
    if (out_len)
        *out_len = o;
    return 0;
}
tin_status tin_path_join(const char *base, usize base_len, const char *child, usize child_len, u32 flags, char *out, usize out_cap, usize *out_len)
{
    if (!child || !out)
        return -err_fault;
    if (base_len > 0 && !base)
        return -err_fault;
    if (has_nul(child, child_len) || (base && has_nul(base, base_len)))
        return -err_inval;
    tin_path_ctx ctx;
    ctx.size_ = sizeof(ctx);
    ctx.cwd_ = tin_path_is_abs(child, child_len, flags) ? (const char *)0 : base;
    ctx.cwd_len_ = ctx.cwd_ ? base_len : 0;
    ctx.flags_ = flags;
    return tin_path_resolve(child, child_len, &ctx, out, out_cap, out_len);
}
tin_status tin_path_split(const char *in, usize in_len, u32 flags, char *out_dir, usize dir_cap, usize *out_dir_len, char *out_base, usize base_cap, usize *out_base_len)
{
    if (!in || (out_dir && dir_cap == 0) || (out_base && base_cap == 0))
        return -err_fault;
    if (has_nul(in, in_len))
        return -err_inval;
    usize end = in_len;
    while (end > 1 && is_sep(in[end - 1], flags))
        end--;
    if (end == 0)
    {
        if (out_dir)
            out_dir[0] = '\0';
        if (out_dir_len)
            *out_dir_len = 0;
        if (out_base)
            out_base[0] = '\0';
        if (out_base_len)
            *out_base_len = 0;
        return 0;
    }
    if (end == 1 && is_sep(in[0], flags))
    {
        if (out_dir)
        {
            if (dir_cap < 2)
                return -err_range;
            out_dir[0] = '/';
            out_dir[1] = '\0';
        }
        if (out_dir_len)
            *out_dir_len = 1;
        if (out_base)
            out_base[0] = '\0';
        if (out_base_len)
            *out_base_len = 0;
        return 0;
    }
    usize slash = end;
    bool found = false;
    for (usize i = end; i > 0; i--)
    {
        if (is_sep(in[i - 1], flags))
        {
            slash = i - 1;
            found = true;
            break;
        }
    }
    usize dlen = found ? (slash == 0 ? 1 : slash) : 0;
    usize blen = found ? (end - slash - 1) : end;
    const char *bptr = found ? (in + slash + 1) : in;
    if (out_dir)
    {
        if (dlen + 1 > dir_cap)
            return -err_range;
        for (usize i = 0; i < dlen; i++)
            out_dir[i] = (found && slash == 0) ? '/' : (is_sep(in[i], flags) && !(flags & TIN_PATH_RAW) ? '/' : in[i]);
        out_dir[dlen] = '\0';
    }
    if (out_dir_len)
        *out_dir_len = dlen;
    if (out_base)
    {
        if (blen + 1 > base_cap)
            return -err_range;
        for (usize i = 0; i < blen; i++)
            out_base[i] = bptr[i];
        out_base[blen] = '\0';
    }
    if (out_base_len)
        *out_base_len = blen;
    return 0;
}
tin_status tin_path_to_dos(const char *in, usize in_len, char *out, usize out_cap, usize *out_len)
{
    if (!in || !out)
        return -err_fault;
    if (out_cap < 2)
        return -err_range;
    if (has_nul(in, in_len))
        return -err_inval;
    bool has_drive = (in_len >= 2 && is_alpha(in[0]) && in[1] == ':');
    bool add_drive = (!has_drive && in_len > 0 && (in[0] == '/' || in[0] == '\\'));
    usize extra = add_drive ? 2 : 0;
    bool need_root_slash = (has_drive && in_len == 2);
    if (in_len + extra + (need_root_slash ? 1 : 0) + 1 > out_cap)
        return -err_range;
    usize o = 0;
    if (add_drive)
    {
        out[o++] = 'C';
        out[o++] = ':';
    }
    for (usize i = 0; i < in_len; i++)
        out[o++] = (in[i] == '/') ? '\\' : in[i];
    if (need_root_slash)
        out[o++] = '\\';
    out[o] = '\0';
    if (out_len)
        *out_len = o;
    return 0;
}
tin_status tin_path_to_posix(const char *in, usize in_len, char *out, usize out_cap, usize *out_len)
{
    if (!in || !out)
        return -err_fault;
    if (out_cap < 2)
        return -err_range;
    if (has_nul(in, in_len))
        return -err_inval;
    usize start = 0;
    if (in_len >= 2 && is_alpha(in[0]) && in[1] == ':')
        start = 2;
    usize rem = in_len - start;
    bool need_slash = (start == 2 && rem == 0);
    if (rem + (need_slash ? 1 : 0) + 1 > out_cap)
        return -err_range;
    usize o = 0;
    if (need_slash)
        out[o++] = '/';
    for (usize i = start; i < in_len; i++)
        out[o++] = (in[i] == '\\') ? '/' : in[i];
    out[o] = '\0';
    if (out_len)
        *out_len = o;
    return 0;
}

// end
