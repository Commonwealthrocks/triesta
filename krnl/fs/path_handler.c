// path_handler.c
// last updated: 27/12/2026
#include "path_handler.h"
#include "core/lock.h"
#include "fs/vfs.h"
#include "mm/heap.h"
#include "posix/errno.h"
#include "types.h"
static int path__len(const char *s)
{
    int len = 0;
    while (s[len])
        len++;
    return len;
}
static void path__copy(char *dst, const char *src, int max)
{
    if (!dst || max <= 0)
        return;
    int i = 0;
    while (src && src[i] && i < max - 1)
    {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}
static bool is_alpha(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
static char to_upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}
static char to_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}
static bool is_sep(char c)
{
    return c == '/';
}
static bool is_str_case_eq(const char *s1, const char *s2)
{
    int i = 0;
    while (s1[i] != '\0' && s2[i] != '\0')
    {
        if (to_lower(s1[i]) != to_lower(s2[i]))
            return false;
        i++;
    }
    return to_lower(s1[i]) == to_lower(s2[i]);
}
bool path__parse_drive_prefix(const char *path, int *out_prefix_len, char *out_label, int label_cap, char *out_id, int id_cap)
{
    if (!path)
        return false;
    // single-letter DOS drive: A: .. Z:
    if (is_alpha(path[0]) && path[1] == ':')
    {
        if (out_prefix_len)
            *out_prefix_len = 2;
        if (out_label && label_cap >= 3)
        {
            out_label[0] = to_upper(path[0]);
            out_label[1] = ':';
            out_label[2] = '\0';
        }
        if (out_id && id_cap >= 2)
        {
            out_id[0] = to_lower(path[0]);
            out_id[1] = '\0';
        }
        return true;
    }
    // multi-tier overflow drive: _2A: .. _99Z:
    if (path[0] == '_' && path[1] >= '2' && path[1] <= '9')
    {
        int i = 1;
        while (path[i] >= '0' && path[i] <= '9' && i < 8)
            i++;
        if (is_alpha(path[i]) && path[i + 1] == ':')
        {
            int plen = i + 2;
            if (out_prefix_len)
                *out_prefix_len = plen;
            if (out_label && label_cap > plen)
            {
                for (int k = 0; k < i; k++)
                    out_label[k] = path[k];
                out_label[i] = to_upper(path[i]);
                out_label[i + 1] = ':';
                out_label[plen] = '\0';
            }
            if (out_id && id_cap > i + 1)
            {
                for (int k = 0; k < i; k++)
                    out_id[k] = path[k];
                out_id[i] = to_lower(path[i]);
                out_id[i + 1] = '\0';
            }
            return true;
        }
    }
    return false;
}
static bool is_src_or_bin_ext(const char *ext)
{
    if (!ext || *ext != '.')
        return false;
    ext++;
    return is_str_case_eq(ext, "c") || is_str_case_eq(ext, "h") || is_str_case_eq(ext, "o") || is_str_case_eq(ext, "elf") || is_str_case_eq(ext, "s") || is_str_case_eq(ext, "asm") || is_str_case_eq(ext, "cpp");
}
static bool is_reserved_dev_token(const char *token, char *out_canon)
{
    if (!token || !token[0])
        return false;
    const char *dot = 0;
    int i = 0;
    while (token[i])
    {
        if (token[i] == '.')
            dot = &token[i];
        i++;
    }
    // do NOT hijack developer source or binary filenames
    if (dot && is_src_or_bin_ext(dot))
        return false;
    char clean[32];
    int len = 0;
    while (token[len] && token[len] != '.' && token[len] != ':' && len < 30)
    {
        clean[len] = token[len];
        len++;
    }
    clean[len] = '\0';
    if (len == 0)
        return false;
    if (is_str_case_eq(clean, "NUL") || is_str_case_eq(clean, "null"))
    {
        if (out_canon)
            path__copy(out_canon, "NUL", 32);
        return true;
    }
    if (is_str_case_eq(clean, "ZERO") || is_str_case_eq(clean, "zero"))
    {
        if (out_canon)
            path__copy(out_canon, "ZERO", 32);
        return true;
    }
    if (is_str_case_eq(clean, "CON") || is_str_case_eq(clean, "console"))
    {
        if (out_canon)
            path__copy(out_canon, "CON", 32);
        return true;
    }
    if (is_str_case_eq(clean, "COM1") || is_str_case_eq(clean, "AUX") || is_str_case_eq(clean, "ttyS0") || is_str_case_eq(clean, "serial"))
    {
        if (out_canon)
            path__copy(out_canon, "COM1", 32);
        return true;
    }
    if (is_str_case_eq(clean, "CSPRNG") || is_str_case_eq(clean, "RANDOM") || is_str_case_eq(clean, "URANDOM"))
    {
        if (out_canon)
            path__copy(out_canon, "CSPRNG", 32);
        return true;
    }
    if (is_str_case_eq(clean, "AUDIO") || is_str_case_eq(clean, "SND") || is_str_case_eq(clean, "SOUND") || is_str_case_eq(clean, "SPEAKER") || is_str_case_eq(clean, "dsp"))
    {
        if (out_canon)
            path__copy(out_canon, "AUDIO", 32);
        return true;
    }
    if (is_str_case_eq(clean, "CLOCK$") || is_str_case_eq(clean, "CLOCK"))
    {
        if (out_canon)
            path__copy(out_canon, "CLOCK$", 32);
        return true;
    }
    if (is_str_case_eq(clean, "PRN") || is_str_case_eq(clean, "LPT1") ||
        is_str_case_eq(clean, "LPT") || is_str_case_eq(clean, "printer") ||
        is_str_case_eq(clean, "lp0"))
    {
        if (out_canon)
            path__copy(out_canon, "PRN", 32);
        return true;
    }
    if (is_str_case_eq(clean, "LOG") || is_str_case_eq(clean, "KMSG"))
    {
        if (out_canon)
            path__copy(out_canon, "LOG", 32);
        return true;
    }
    return false;
}
static bool is_dos_dev_token(const char *token, char *out_canon)
{
    if (!token || !token[0])
        return false;
    for (int i = 0; token[i]; i++)
    {
        if (token[i] == '.' || token[i] == ':')
            return false;
    }
    if (is_str_case_eq(token, "NUL"))
    {
        if (out_canon)
            path__copy(out_canon, "null", 32);
        return true;
    }
    if (is_str_case_eq(token, "CON"))
    {
        if (out_canon)
            path__copy(out_canon, "console", 32);
        return true;
    }
    if (is_str_case_eq(token, "AUX") || is_str_case_eq(token, "COM1"))
    {
        if (out_canon)
            path__copy(out_canon, "ttyS0", 32);
        return true;
    }
    if (is_str_case_eq(token, "PRN") || is_str_case_eq(token, "LPT1") || is_str_case_eq(token, "LPT"))
    {
        if (out_canon)
            path__copy(out_canon, "lp0", 32);
        return true;
    }
    if (is_str_case_eq(token, "CLOCK$"))
    {
        if (out_canon)
            path__copy(out_canon, "clock", 32);
        return true;
    }
    return false;
}
#define MAX_POSIX_ALIASES 24
struct posix_alias_ent
{
    char prefix_[64];
    int prefix_len_;
    char target_[128];
    int target_len_;
};
static smp_spinlock_t alias_lock__ = SMP_SPINLOCK_INIT;
static int dyn_alias_cnt__ = 0;
static struct posix_alias_ent dyn_aliases__[MAX_POSIX_ALIASES];
static void path__set_entry(struct posix_alias_ent *e, const char *pfx, const char *tgt)
{
    int plen = path__len(pfx);
    int tlen = path__len(tgt);
    if (plen >= 64)
        plen = 63;
    if (tlen >= 128)
        tlen = 127;
    for (int i = 0; i < plen; i++)
        e->prefix_[i] = pfx[i];
    e->prefix_[plen] = '\0';
    e->prefix_len_ = plen;
    for (int i = 0; i < tlen; i++)
        e->target_[i] = tgt[i];
    e->target_[tlen] = '\0';
    e->target_len_ = tlen;
}
void path__set_posix_aliases(const char prefixes[][64], const char targets[][128], int count)
{
    struct posix_alias_ent sorted[MAX_POSIX_ALIASES];
    int n = 0;
    for (int i = 0; i < count && n < MAX_POSIX_ALIASES; i++)
    {
        if (!prefixes[i][0] || !targets[i][0] || prefixes[i][0] != '/' || targets[i][0] != '/')
            continue;
        if (path__len(prefixes[i]) == path__len(targets[i]))
        {
            bool eq = true;
            for (int k = 0; prefixes[i][k]; k++)
            {
                if (prefixes[i][k] != targets[i][k])
                {
                    eq = false;
                    break;
                }
            }
            if (eq)
                continue;
        }
        path__set_entry(&sorted[n], prefixes[i], targets[i]);
        n++;
    }
    for (int i = 0; i < n; i++)
    {
        for (int j = i + 1; j < n; j++)
        {
            if (sorted[j].prefix_len_ > sorted[i].prefix_len_)
            {
                struct posix_alias_ent tmp = sorted[i];
                sorted[i] = sorted[j];
                sorted[j] = tmp;
            }
        }
    }
    irq_flags_t f;
    spin_lock_irqsave(&alias_lock__, &f);
    dyn_alias_cnt__ = n;
    for (int i = 0; i < n; i++)
        dyn_aliases__[i] = sorted[i];
    spin_unlock_irqrestore(&alias_lock__, f);
}
static int path__apply_posix_aliases(char *path, int out_sz)
{
    struct posix_alias
    {
        const char *prefix_;
        int prefix_len_;
        const char *target_;
        int target_len_;
    };
    static const struct posix_alias defaults[] =
        {
            {"/usr/x86_64-pc-triesta", 22, "/System/POSIX/Target/x86_64-pc-triesta", 38},
            {"/usr/libexec", 12, "/System/POSIX/Libexec", 21},
            {"/usr/include", 12, "/System/POSIX/Include", 21},
            {"/usr/lib", 8, "/System/POSIX/Lib", 17},
            {"/usr/bin", 8, "/System/Commands", 16},
            {"/dev/shm", 8, "/tmp/.shm", 9},
            {"/usr", 4, "/System/POSIX", 13},
            {"/bin", 4, "/System/Commands", 16},
            {"/lib", 4, "/System/Libraries", 17},
            {"/etc", 4, "/System/Configuration", 21},
            {"/mnt", 4, "/System/Drives", 14},
            {"/dev", 4, "/System/Drivers", 15},
            {"/proc", 5, "/System/Process", 15},
            {"/sys", 4, "/System/Hardware", 16},
            {"/temp", 5, "/tmp", 4}};
    irq_flags_t f;
    spin_lock_irqsave(&alias_lock__, &f);
    for (int i = 0; i < dyn_alias_cnt__; i++)
    {
        int plen = dyn_aliases__[i].prefix_len_;
        bool is_match = true;
        for (int k = 0; k < plen; k++)
        {
            if (to_lower(path[k]) != to_lower(dyn_aliases__[i].prefix_[k]))
            {
                is_match = false;
                break;
            }
        }
        if (is_match && (path[plen] == '\0' || path[plen] == '/'))
        {
            char tgt[128];
            int tlen = dyn_aliases__[i].target_len_;
            for (int k = 0; k < tlen; k++)
                tgt[k] = dyn_aliases__[i].target_[k];
            spin_unlock_irqrestore(&alias_lock__, f);
            int tail_len = path__len(path + plen);
            if (tlen + tail_len + 1 > out_sz)
                return -err_nametoolong;
            if (tlen > plen)
            {
                for (int k = tail_len; k >= 0; k--)
                    path[tlen + k] = path[plen + k];
            }
            else if (tlen < plen)
            {
                for (int k = 0; k <= tail_len; k++)
                    path[tlen + k] = path[plen + k];
            }
            for (int k = 0; k < tlen; k++)
                path[k] = tgt[k];
            return 0;
        }
    }
    spin_unlock_irqrestore(&alias_lock__, f);
    for (u32 i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++)
    {
        int plen = defaults[i].prefix_len_;
        bool is_match = true;
        for (int k = 0; k < plen; k++)
        {
            if (to_lower(path[k]) != to_lower(defaults[i].prefix_[k]))
            {
                is_match = false;
                break;
            }
        }
        if (is_match && (path[plen] == '\0' || path[plen] == '/'))
        {
            int tlen = defaults[i].target_len_;
            int tail_len = path__len(path + plen);
            if (tlen + tail_len + 1 > out_sz)
                return -err_nametoolong;
            if (tlen > plen)
            {
                for (int k = tail_len; k >= 0; k--)
                    path[tlen + k] = path[plen + k];
            }
            else if (tlen < plen)
            {
                for (int k = 0; k <= tail_len; k++)
                    path[tlen + k] = path[plen + k];
            }
            for (int k = 0; k < tlen; k++)
                path[k] = defaults[i].target_[k];
            return 0;
        }
    }
    return 0;
}
static void path__rewrite_c_drive_alias(char *path, int out_sz)
{
    const char *pfx = "/system/drives/c";
    int plen = 16;
    for (int i = 0; i < plen; i++)
    {
        if (to_lower(path[i]) != pfx[i])
            return;
    }
    if (path[plen] == '\0')
    {
        path__copy(path, "/", out_sz);
    }
    else if (path[plen] == '/')
    {
        int tail_len = path__len(path + plen);
        for (int k = 0; k <= tail_len; k++)
            path[k] = path[plen + k];
    }
}
static int path__join_buf(const char *base, const char *tail, char *out, int out_sz)
{
    int ci = 0;
    if (base && base[0])
    {
        int blen = path__len(base);
        if (blen >= out_sz)
        {
            out[0] = '\0';
            return -err_nametoolong;
        }
        for (int i = 0; i < blen; i++)
            out[ci++] = base[i];
    }
    if (tail && tail[0])
    {
        if (ci > 0 && !is_sep(out[ci - 1]) && !is_sep(tail[0]))
        {
            if (ci >= out_sz - 1)
            {
                out[0] = '\0';
                return -err_nametoolong;
            }
            out[ci++] = '/';
        }
        else if (ci > 0 && is_sep(out[ci - 1]) && is_sep(tail[0]))
        {
            tail++;
        }
        int k = 0;
        while (tail[k])
        {
            if (ci >= out_sz - 1)
            {
                out[0] = '\0';
                return -err_nametoolong;
            }
            out[ci++] = tail[k++];
        }
    }
    if (ci == 0 && out_sz >= 2)
        out[ci++] = '/';
    out[ci] = '\0';
    return 0;
}
int path__norm(const char *in_path, char *out_path, int out_sz)
{
    if (!in_path || !out_path || out_sz < 2)
        return -err_inval;
    int out_idx = 0;
    out_path[out_idx++] = '/';
    int in_idx = 0;
    while (in_path[in_idx] != '\0')
    {
        if (in_path[in_idx] == '/')
        {
            in_idx++;
            continue;
        }
        int start = in_idx;
        while (in_path[in_idx] != '\0' && in_path[in_idx] != '/')
            in_idx++;
        int len = in_idx - start;
        if (len > 255)
        {
            out_path[0] = '\0';
            return -err_nametoolong;
        }
        if (len == 1 && in_path[start] == '.')
        {
            // skip current dir marker
        }
        else if (len == 2 && in_path[start] == '.' && in_path[start + 1] == '.')
        {
            while (out_idx > 1 && out_path[out_idx - 1] != '/')
                out_idx--;
            if (out_idx > 1)
                out_idx--;
        }
        else
        {
            int need = len + (out_idx > 1 ? 1 : 0);
            if (out_idx + need >= out_sz)
            {
                out_path[0] = '\0';
                return -err_nametoolong;
            }
            if (out_idx > 1)
                out_path[out_idx++] = '/';
            for (int i = 0; i < len; i++)
                out_path[out_idx++] = in_path[start + i];
        }
    }
    if (out_idx == 1 && out_path[0] == '/')
    {
        out_path[1] = '\0';
    }
    else
    {
        if (out_idx > 1 && out_path[out_idx - 1] == '/')
            out_idx--;
        if (out_idx >= out_sz)
        {
            out_path[0] = '\0';
            return -err_nametoolong;
        }
        out_path[out_idx] = '\0';
    }
    return 0;
}
int path__norm_full(const char *in_path, const char *cwd, char *out_path, int out_sz)
{
    if (!in_path || !out_path || out_sz < 2)
        return -err_inval;
    int pfx_len = 0;
    char drv_label[12] = {0};
    char drv_id[12] = {0};
    bool has_drv = path__parse_drive_prefix(in_path, &pfx_len, drv_label, sizeof(drv_label), drv_id, sizeof(drv_id));
    if (!has_drv && is_sep(in_path[0]))
    {
        const char *trimmed = in_path;
        while (is_sep(*trimmed))
            trimmed++;
        int sub_pfx = 0;
        if (path__parse_drive_prefix(trimmed, &sub_pfx, drv_label, sizeof(drv_label), drv_id, sizeof(drv_id)) &&
            (trimmed[sub_pfx] == '\0' || is_sep(trimmed[sub_pfx])))
        {
            has_drv = true;
            in_path = trimmed;
            pfx_len = sub_pfx;
        }
        else
        {
            drv_label[0] = '\0';
            drv_id[0] = '\0';
        }
    }
    const char *dev_prefix = has_drv ? (in_path + pfx_len) : in_path;
    bool is_abs_dev = is_sep(dev_prefix[0]);
    if (is_abs_dev)
    {
        while (*dev_prefix == '/')
            dev_prefix++;
    }
    if (is_abs_dev &&
        (dev_prefix[0] == 'd' || dev_prefix[0] == 'D') &&
        (dev_prefix[1] == 'e' || dev_prefix[1] == 'E') &&
        (dev_prefix[2] == 'v' || dev_prefix[2] == 'V') &&
        dev_prefix[3] == '/')
    {
        const char *dev_target = dev_prefix + 4;
        while (*dev_target == '/')
            dev_target++;
        char canon[32];
        if (is_reserved_dev_token(dev_target, canon))
        {
            int dlen = 5 + path__len(canon);
            if (dlen >= out_sz)
            {
                out_path[0] = '\0';
                return -err_nametoolong;
            }
            path__copy(out_path, "/dev/", out_sz);
            int cur_len = path__len(out_path);
            int ci = 0;
            while (canon[ci] && cur_len < out_sz - 1)
                out_path[cur_len++] = canon[ci++];
            out_path[cur_len] = '\0';
            return path__apply_posix_aliases(out_path, out_sz);
        }
    }
    const char *p = has_drv ? (in_path + pfx_len) : in_path;
    const char *last_comp = p;
    for (int i = 0; p[i]; i++)
    {
        if (p[i] == '/')
            last_comp = &p[i + 1];
    }
    while (*last_comp == '/')
        last_comp++;
    if (*last_comp && !is_str_case_eq(last_comp, "dev"))
    {
        char canon[32];
        if (is_dos_dev_token(last_comp, canon))
        {
            int dlen = 5 + path__len(canon);
            if (dlen >= out_sz)
            {
                out_path[0] = '\0';
                return -err_nametoolong;
            }
            path__copy(out_path, "/dev/", out_sz);
            int cur_len = path__len(out_path);
            int ci = 0;
            while (canon[ci] && cur_len < out_sz - 1)
                out_path[cur_len++] = canon[ci++];
            out_path[cur_len] = '\0';
            return path__apply_posix_aliases(out_path, out_sz);
        }
    }
    if (!has_drv && in_path[0] == '\0')
    {
        out_path[0] = '\0';
        return -err_noent;
    }
    char *work = vfs__path_alloc();
    char *before = vfs__path_alloc();
    char *combined = 0;
    if (!work || !before)
    {
        vfs__path_free(work);
        vfs__path_free(before);
        out_path[0] = '\0';
        return -err_nomem;
    }
    const char *path_to_norm = in_path;
    if (has_drv)
    {
        combined = vfs__path_alloc();
        if (!combined)
        {
            vfs__path_free(work);
            vfs__path_free(before);
            out_path[0] = '\0';
            return -err_nomem;
        }
        const char *tail = in_path + pfx_len;
        char drv_mp[VFS_MOUNT_PATH_MAX];
        if (vfs__resolve_drive(drv_label, drv_mp, (int)sizeof(drv_mp)) != 0)
        {
            // unmounted drive; NEVER fucking ever silently alias onto C:/!!!
            char sentinel[32];
            path__copy(sentinel, "/__unmounted__/", (int)sizeof(sentinel));
            int sl = path__len(sentinel);
            for (int k = 0; drv_id[k] && sl < (int)sizeof(sentinel) - 1; k++)
                sentinel[sl++] = drv_id[k];
            sentinel[sl] = '\0';
            int jrc = path__join_buf(sentinel, tail, combined, VFS_PATH_MAX);
            if (jrc < 0)
            {
                vfs__path_free(combined);
                vfs__path_free(work);
                vfs__path_free(before);
                out_path[0] = '\0';
                return jrc;
            }
            int rn = path__norm(combined, out_path, out_sz);
            vfs__path_free(combined);
            vfs__path_free(work);
            vfs__path_free(before);
            return rn;
        }
        int jrc = 0;
        if (tail[0] == '\0' || is_sep(tail[0]))
        {
            jrc = path__join_buf(drv_mp, tail, combined, VFS_PATH_MAX);
        }
        else
        {
            char cwd_label[12] = {0};
            const char *base = drv_mp;
            if (cwd && cwd[0] && vfs__match_drive_for_path(cwd, cwd_label, (int)sizeof(cwd_label), 0) == 0 &&
                is_str_case_eq(cwd_label, drv_label))
                base = cwd;
            jrc = path__join_buf(base, tail, combined, VFS_PATH_MAX);
        }
        if (jrc < 0)
        {
            vfs__path_free(combined);
            vfs__path_free(work);
            vfs__path_free(before);
            out_path[0] = '\0';
            return jrc;
        }
        path_to_norm = combined;
    }
    else if (in_path[0] != '/')
    {
        combined = vfs__path_alloc();
        if (!combined)
        {
            vfs__path_free(work);
            vfs__path_free(before);
            out_path[0] = '\0';
            return -err_nomem;
        }
        int jrc = path__join_buf((cwd && cwd[0]) ? cwd : "/", in_path, combined, VFS_PATH_MAX);
        if (jrc < 0)
        {
            vfs__path_free(combined);
            vfs__path_free(work);
            vfs__path_free(before);
            out_path[0] = '\0';
            return jrc;
        }
        path_to_norm = combined;
    }
    int nrc = path__norm(path_to_norm, work, VFS_PATH_MAX);
    vfs__path_free(combined);
    if (nrc < 0)
    {
        vfs__path_free(work);
        vfs__path_free(before);
        out_path[0] = '\0';
        return nrc;
    }
    for (int pass = 0; pass < 128; pass++)
    {
        path__copy(before, work, VFS_PATH_MAX);
        int arc = path__apply_posix_aliases(work, VFS_PATH_MAX);
        if (arc < 0)
        {
            vfs__path_free(work);
            vfs__path_free(before);
            out_path[0] = '\0';
            return arc;
        }
        path__rewrite_c_drive_alias(work, VFS_PATH_MAX);
        if (is_str_case_eq(before, work))
            break;
    }
    int rc = path__norm(work, out_path, out_sz);
    vfs__path_free(work);
    vfs__path_free(before);
    return rc;
}

// end