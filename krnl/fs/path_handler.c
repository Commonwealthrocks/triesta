// path_handler.c
// last updated: 21/11/2026
#include "path_handler.h"
#include "core/lock.h"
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
    int i = 0;
    while (src[i] && i < max - 1)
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
static bool has_drive_letter(const char *path)
{
    return is_alpha(path[0]) && path[1] == ':';
}
static bool is_sep(char c)
{
    return c == '/' || c == '\\';
}
static bool is_str_case_eq(const char *s1, const char *s2)
{
    int i = 0;
    while (s1[i] != '\0' && s2[i] != '\0')
    {
        char c1 = s1[i];
        char c2 = s2[i];
        if (c1 >= 'A' && c1 <= 'Z')
            c1 += 32;
        if (c2 >= 'A' && c2 <= 'Z')
            c2 += 32;
        if (c1 != c2)
            return false;
        i++;
    }
    char c1 = s1[i];
    char c2 = s2[i];
    if (c1 >= 'A' && c1 <= 'Z')
        c1 += 32;
    if (c2 >= 'A' && c2 <= 'Z')
        c2 += 32;
    return c1 == c2;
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
    if (is_str_case_eq(clean, "CON") || is_str_case_eq(clean, "console") || is_str_case_eq(clean, "tty"))
    {
        if (out_canon)
            path__copy(out_canon, "CON", 32);
        return true;
    }
    if (is_str_case_eq(clean, "COM1") || is_str_case_eq(clean, "AUX") ||
        is_str_case_eq(clean, "ttyS0") || is_str_case_eq(clean, "serial"))
    {
        if (out_canon)
            path__copy(out_canon, "COM1", 32);
        return true;
    }
    if (is_str_case_eq(clean, "CSPRNG") || is_str_case_eq(clean, "RANDOM") ||
        is_str_case_eq(clean, "URANDOM"))
    {
        if (out_canon)
            path__copy(out_canon, "CSPRNG", 32);
        return true;
    }
    if (is_str_case_eq(clean, "AUDIO") || is_str_case_eq(clean, "SND") ||
        is_str_case_eq(clean, "SOUND") || is_str_case_eq(clean, "SPEAKER") ||
        is_str_case_eq(clean, "dsp"))
    {
        if (out_canon)
            path__copy(out_canon, "AUDIO", 32);
        return true;
    }
    if (is_str_case_eq(clean, "CLOCK$") || is_str_case_eq(clean, "CLOCK") ||
        is_str_case_eq(clean, "RTC"))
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
    const char *dot = 0;
    int i = 0;
    while (token[i])
    {
        if (token[i] == '.')
            dot = &token[i];
        i++;
    }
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
    if (is_str_case_eq(clean, "NUL"))
    {
        if (out_canon)
            path__copy(out_canon, "null", 32);
        return true;
    }
    if (is_str_case_eq(clean, "CON"))
    {
        if (out_canon)
            path__copy(out_canon, "console", 32);
        return true;
    }
    if (is_str_case_eq(clean, "AUX") || is_str_case_eq(clean, "COM1"))
    {
        if (out_canon)
            path__copy(out_canon, "ttyS0", 32);
        return true;
    }
    if (is_str_case_eq(clean, "PRN") || is_str_case_eq(clean, "LPT1") || is_str_case_eq(clean, "LPT"))
    {
        if (out_canon)
            path__copy(out_canon, "lp0", 32);
        return true;
    }
    if (is_str_case_eq(clean, "CLOCK$"))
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
static void path__apply_posix_aliases(char *path, int out_sz)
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
            {"/usr", 4, "/System/POSIX", 13},
            {"/bin", 4, "/System/Commands", 16},
            {"/lib", 4, "/System/Libraries", 17},
            {"/etc", 4, "/System/Configuration", 21}};
    irq_flags_t f;
    spin_lock_irqsave(&alias_lock__, &f);
    for (int i = 0; i < dyn_alias_cnt__; i++)
    {
        int plen = dyn_aliases__[i].prefix_len_;
        bool is_match = true;
        for (int k = 0; k < plen; k++)
        {
            if (path[k] != dyn_aliases__[i].prefix_[k])
            {
                is_match = false;
                break;
            }
        }
        if (is_match && (path[plen] == '\0' || path[plen] == '/'))
        {
            char rewritten[512];
            int tlen = dyn_aliases__[i].target_len_;
            int tail_len = path__len(path + plen);
            if (tlen + tail_len + 1 <= (int)sizeof(rewritten) && tlen + tail_len + 1 <= out_sz)
            {
                for (int k = 0; k < tlen; k++)
                    rewritten[k] = dyn_aliases__[i].target_[k];
                for (int k = 0; k <= tail_len; k++)
                    rewritten[tlen + k] = path[plen + k];
                path__copy(path, rewritten, out_sz);
            }
            spin_unlock_irqrestore(&alias_lock__, f);
            return;
        }
    }
    spin_unlock_irqrestore(&alias_lock__, f);
    for (u32 i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++)
    {
        int plen = defaults[i].prefix_len_;
        bool is_match = true;
        for (int k = 0; k < plen; k++)
        {
            if (path[k] != defaults[i].prefix_[k])
            {
                is_match = false;
                break;
            }
        }
        if (is_match && (path[plen] == '\0' || path[plen] == '/'))
        {
            char rewritten[512];
            int tlen = defaults[i].target_len_;
            int tail_len = path__len(path + plen);
            if (tlen + tail_len + 1 <= (int)sizeof(rewritten) && tlen + tail_len + 1 <= out_sz)
            {
                for (int k = 0; k < tlen; k++)
                    rewritten[k] = defaults[i].target_[k];
                for (int k = 0; k <= tail_len; k++)
                    rewritten[tlen + k] = path[plen + k];
                path__copy(path, rewritten, out_sz);
            }
            return;
        }
    }
}
void path__norm(const char *in_path, char *out_path, int out_sz)
{
    if (!in_path || !out_path || out_sz < 2)
        return;
    int out_idx = 0;
    out_path[out_idx++] = '/';
    int in_idx = 0;
    while (in_path[in_idx] != '\0' && out_idx < out_sz - 1)
    {
        if (in_path[in_idx] == '/' || in_path[in_idx] == '\\')
        {
            in_idx++;
            continue;
        }
        int start = in_idx;
        while (in_path[in_idx] != '\0' && in_path[in_idx] != '/' && in_path[in_idx] != '\\')
            in_idx++;
        int len = in_idx - start;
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
            if (out_idx > 1 && out_idx < out_sz - 1)
                out_path[out_idx++] = '/';
            for (int i = 0; i < len && out_idx < out_sz - 1; i++)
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
            out_idx = out_sz - 1;
        out_path[out_idx] = '\0';
    }
}
void path__norm_full(const char *in_path, const char *cwd, char *out_path, int out_sz)
{
    if (!in_path || !out_path || out_sz < 2)
        return;
    const char *dev_prefix = in_path;
    if (has_drive_letter(dev_prefix))
        dev_prefix += 2;
    while (*dev_prefix == '/' || *dev_prefix == '\\')
        dev_prefix++;
    if ((dev_prefix[0] == 'd' || dev_prefix[0] == 'D') &&
        (dev_prefix[1] == 'e' || dev_prefix[1] == 'E') &&
        (dev_prefix[2] == 'v' || dev_prefix[2] == 'V') &&
        (dev_prefix[3] == '/' || dev_prefix[3] == '\\'))
    {
        const char *dev_target = dev_prefix + 4;
        while (*dev_target == '/' || *dev_target == '\\')
            dev_target++;
        char canon[32];
        if (is_reserved_dev_token(dev_target, canon))
        {
            path__copy(out_path, "/dev/", out_sz);
            int cur_len = path__len(out_path);
            int ci = 0;
            while (canon[ci] && cur_len < out_sz - 1)
                out_path[cur_len++] = canon[ci++];
            out_path[cur_len] = '\0';
            return;
        }
    }
    const char *p = in_path;
    if (has_drive_letter(p))
        p += 2;
    const char *last_comp = p;
    for (int i = 0; p[i]; i++)
    {
        if (p[i] == '/' || p[i] == '\\')
            last_comp = &p[i + 1];
    }
    while (*last_comp == '/' || *last_comp == '\\')
        last_comp++;
    if (*last_comp && !is_str_case_eq(last_comp, "dev"))
    {
        char canon[32];
        if (is_dos_dev_token(last_comp, canon))
        {
            path__copy(out_path, "/dev/", out_sz);
            int cur_len = path__len(out_path);
            int ci = 0;
            while (canon[ci] && cur_len < out_sz - 1)
                out_path[cur_len++] = canon[ci++];
            out_path[cur_len] = '\0';
            return;
        }
    }
    const char *path_to_norm = in_path;
    if (has_drive_letter(in_path))
        path_to_norm = in_path + 2;
    char combined[512];
    if (path_to_norm[0] != '\0' && !is_sep(path_to_norm[0]))
    {
        int ci = 0;
        int cwd_len = path__len(cwd);
        for (int i = 0; i < cwd_len && ci < 500; i++)
            combined[ci++] = cwd[i];
        if (ci > 0 && !is_sep(combined[ci - 1]))
            combined[ci++] = '/';
        int k = 0;
        while (path_to_norm[k] && ci < 510)
            combined[ci++] = path_to_norm[k++];
        combined[ci] = '\0';
        path_to_norm = combined;
    }
    else if (path_to_norm[0] == '\0')
    {
        if (has_drive_letter(in_path))
            path__copy(combined, "/", 512);
        else
            path__copy(combined, cwd ? cwd : "/", 512);
        path_to_norm = combined;
    }
    path__norm(path_to_norm, out_path, out_sz);
    path__apply_posix_aliases(out_path, out_sz);
}

// end