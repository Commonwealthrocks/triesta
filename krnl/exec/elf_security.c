// elf_security.c
// last updated: 20/11/2026
#include "elf_internal.h"
#include "core/serial.h"
#include "crypto/random.h"
#include "security/sandbox.h"
#include "fs/path_handler.h"
#include "mm/heap.h"
#include "dlib/string.h"
static bool is_elf_prefix(const char *s, const char *prefix)
{
    while (*prefix)
    {
        if (*s++ != *prefix++)
            return false;
    }
    return true;
}
bool is_elf_unsafe_env(const char *kv)
{
    if (!kv)
        return true;
    if (is_elf_prefix(kv, "LD_"))
        return true;
    const char *bad[] =
        {
            "IFS=", "ENV=", "BASH_ENV=", "TMPDIR=", "GCONV_PATH=",
            "LOCPATH=", "NLSPATH=", "HOSTALIASES=", "RES_OPTIONS=", 0};
    for (int i = 0; bad[i]; i++)
    {
        if (is_elf_prefix(kv, bad[i]))
            return true;
    }
    return false;
}
static bool is_elf_case_prefix(const char *s, const char *prefix);

static bool is_elf_nosuid_path(const char *safe_exec_path)
{
    const char *rel = 0;
    struct vfs_mount *mnt = vfs__resolve_mount(safe_exec_path, &rel);
    return (mnt && (mnt->flags_ & MNT_NOSUID)) || is_elf_case_prefix(safe_exec_path, "/tmp/") || is_elf_case_prefix(safe_exec_path, "/temp/");
}
static bool can_elf_honor_setuid(const struct task *cred, const char *safe_exec_path, const struct stat *st)
{
    // sandboxed or chrooted tasks must not escalate privileges on exec
    if (cred && (cred->is_pledge_active_ || cred->is_unveil_active_ || (cred->root_dir_[0] == '/' && cred->root_dir_[1] != '\0')))
        return false;
    if (!st || !(st->mode_ & 04000U))
        return false;
    if (st->mode_ & 022U)
        return false;
    if (is_elf_nosuid_path(safe_exec_path))
        return false;
    return true;
}
void elf__check_setuid(const char *path, const struct task *cred, int *out_euid, int *out_suid, bool *out_secure)
{
    int uid = cred ? cred->uid_ : 0;
    int euid = cred ? cred->euid_ : 0;
    int suid = cred ? cred->suid_ : 0;
    char safe_exec_path[256];
    const char *cur_cwd = vfs__fetch_cur_cwd();
    vfs__norm_task_path(path, (cur_cwd && cur_cwd[0]) ? cur_cwd : "/", safe_exec_path, (int)sizeof(safe_exec_path));
    struct stat st;
    if (vfs__stat(safe_exec_path, &st) == 0 &&
        can_elf_honor_setuid(cred, safe_exec_path, &st))
    {
        euid = (int)st.uid_;
        suid = (int)st.uid_;
    }
    else if (cred)
    {
        suid = euid;
    }
    int cur_euid = cred ? cred->euid_ : 0;
    bool is_sec = (euid != uid || euid != cur_euid);
    if (out_euid)
        *out_euid = euid;
    if (out_suid)
        *out_suid = suid;
    if (out_secure)
        *out_secure = is_sec;
}
static bool is_elf_case_prefix(const char *s, const char *prefix)
{
    if (!s || !prefix)
        return false;
    while (*prefix)
    {
        char a = *s++;
        char b = *prefix++;
        if (a >= 'A' && a <= 'Z')
            a += 32;
        if (b >= 'A' && b <= 'Z')
            b += 32;
        if (a != b)
            return false;
    }
    return true;
}
static bool is_elf_case_eq(const char *a, const char *b)
{
    if (!a || !b)
        return false;
    while (*a && *b)
    {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z')
            ca += 32;
        if (cb >= 'A' && cb <= 'Z')
            cb += 32;
        if (ca != cb)
            return false;
    }
    return *a == '\0' && *b == '\0';
}
static bool is_elf_root_safe_node(const char *path, bool want_dir, struct stat *out_st)
{
    struct stat st;
    if (!path || vfs__stat(path, &st) != 0)
        return false;
    if (want_dir && !st.is_dir_)
        return false;
    if (!want_dir && st.is_dir_)
        return false;
    if (st.uid_ != 0 || (st.mode_ & 022U) != 0)
        return false;
    if (out_st)
        *out_st = st;
    return true;
}
static bool is_elf_ancestors_trusted(const char *safe_path)
{
    if (!safe_path || safe_path[0] != '/')
        return false;
    if (!is_elf_root_safe_node("/", true, 0))
        return false;
    char anc[256];
    int len = 0;
    anc[len++] = '/';
    for (int i = 1; safe_path[i] && len < (int)sizeof(anc) - 1; i++)
    {
        if (safe_path[i] == '/')
        {
            anc[len] = '\0';
            if (len > 1 && !is_elf_root_safe_node(anc, true, 0))
                return false;
        }
        anc[len++] = safe_path[i];
    }
    return true;
}
static bool is_elf_trusted_sys_bin(const char *safe_exec_path, struct stat *out_st)
{
    if (!safe_exec_path || safe_exec_path[0] != '/')
        return false;
    if (cur_task && cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
        return false;
    bool in_trusted_dir =
        is_elf_case_prefix(safe_exec_path, "/system/commands/") ||
        is_elf_case_prefix(safe_exec_path, "/system/server/") ||
        is_elf_case_prefix(safe_exec_path, "/system/posix/") ||
        is_elf_case_prefix(safe_exec_path, "/system/libraries/gcc/") ||
        is_elf_case_eq(safe_exec_path, "/system/shell.elf") ||
        is_elf_case_eq(safe_exec_path, "/system/init.elf") ||
        is_elf_case_eq(safe_exec_path, "/system/asi.elf");
    if (!in_trusted_dir)
        return false;
    if (!is_elf_ancestors_trusted(safe_exec_path))
        return false;
    struct stat lst;
    if (vfs__lstat(safe_exec_path, &lst) != 0 || (lst.mode_ & 0xF000U) == 0xA000U)
        return false;
    return is_elf_root_safe_node(safe_exec_path, false, out_st);
}
#define OZ_MAX_RULES 256
#define OZ_HASH_CACHE_CAP 128
#define OZ_INI_MAX_BYTES 65536U
struct oz_rule
{
    char path_[160];
    bool is_prefix_;
    bool has_hash_;
    bool apply_pledge_;
    u32 pledge_mask_;
    u8 sha256_[32];
};
struct oz_hash_entry
{
    bool valid_;
    u32 dev_;
    u32 ino_;
    u32 size_;
    u32 mtime_;
    u8 sha256_[32];
};
static struct oz_rule oz_rules__[OZ_MAX_RULES];
static int oz_rule_cnt__ = 0;
static bool oz_loaded__ = false;
static bool oz_subsys_enabled__ = true;
static bool oz_allow_unpriv__ = false;
static bool oz_require_hash__ = true;
static u32 oz_ini_mtime__ = 0;
static u32 oz_ini_size__ = 0;
static smp_spinlock_t posix_cache_lock__ = SMP_SPINLOCK_INIT;
static struct oz_hash_entry oz_hash_cache__[OZ_HASH_CACHE_CAP];
static int oz_hash_next__ = 0;
static smp_spinlock_t oz_hash_lock__ = SMP_SPINLOCK_INIT;
static char *oz_find_ch(char *s, char c)
{
    if (!s)
        return 0;
    while (*s)
    {
        if (*s == c)
            return s;
        s++;
    }
    return 0;
}
static int oz_hex_nibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}
static bool oz_parse_sha256_hex(const char *s, u8 out[32])
{
    if (!s)
        return false;
    for (int i = 0; i < 32; i++)
    {
        int hi = oz_hex_nibble(s[i * 2]);
        int lo = oz_hex_nibble(s[i * 2 + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = (u8)((hi << 4) | lo);
    }
    return s[64] == '\0';
}
static char *oz_trim_span(char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    int len = (int)strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n'))
        s[--len] = '\0';
    return s;
}
static void oz_parse_pledge_list(char *spec, bool *out_apply, u32 *out_mask)
{
    *out_apply = false;
    *out_mask = 0;
    spec = oz_trim_span(spec);
    if (!spec[0] || is_elf_case_eq(spec, "unrestricted") || is_elf_case_eq(spec, "all"))
        return;
    u32 mask = 0;
    char *p = spec;
    while (*p)
    {
        while (*p == ',' || *p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        char *tok = p;
        while (*p && *p != ',' && *p != ' ' && *p != '\t')
            p++;
        char save = *p;
        *p = '\0';
        if (is_elf_case_eq(tok, "stdio"))
            mask |= PLEDGE_STDIO;
        else if (is_elf_case_eq(tok, "rpath"))
            mask |= PLEDGE_RPATH;
        else if (is_elf_case_eq(tok, "wpath"))
            mask |= PLEDGE_WPATH;
        else if (is_elf_case_eq(tok, "cpath"))
            mask |= PLEDGE_CPATH;
        else if (is_elf_case_eq(tok, "inet"))
            mask |= PLEDGE_INET;
        else if (is_elf_case_eq(tok, "unix"))
            mask |= PLEDGE_UNIX;
        else if (is_elf_case_eq(tok, "proc"))
            mask |= PLEDGE_PROC;
        else if (is_elf_case_eq(tok, "config"))
            mask |= PLEDGE_CONFIG;
        *p = save;
    }
    if (mask != 0)
    {
        *out_apply = true;
        *out_mask = mask;
    }
}
static void oz_parse_ini_locked(char *buf)
{
    oz_subsys_enabled__ = true;
    oz_allow_unpriv__ = false;
    oz_require_hash__ = true;
    oz_rule_cnt__ = 0;
    int sec = 0;
    char *cur = buf;
    while (cur && *cur)
    {
        char *nl = oz_find_ch(cur, '\n');
        if (nl)
            *nl = '\0';
        char *semi = oz_find_ch(cur, ';');
        if (semi)
            *semi = '\0';
        char *hash = oz_find_ch(cur, '#');
        if (hash)
            *hash = '\0';
        char *line = oz_trim_span(cur);
        cur = nl ? (nl + 1) : 0;
        if (!line[0])
            continue;
        int llen = (int)strlen(line);
        if (line[0] == '[' && line[llen - 1] == ']')
        {
            line[llen - 1] = '\0';
            char *sname = oz_trim_span(line + 1);
            if (is_elf_case_eq(sname, "subsystem"))
                sec = 1;
            else if (is_elf_case_eq(sname, "omission_zone"))
                sec = 2;
            else
                sec = 0;
            continue;
        }
        char *eq = oz_find_ch(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char *key = oz_trim_span(line);
        char *val = oz_trim_span(eq + 1);
        if (sec == 1)
        {
            if (is_elf_case_eq(key, "enabled"))
                oz_subsys_enabled__ = (val[0] != '0');
            else if (is_elf_case_eq(key, "allow_unprivileged"))
                oz_allow_unpriv__ = (val[0] == '1');
            else if (is_elf_case_eq(key, "require_hash"))
                oz_require_hash__ = (val[0] != '0');
        }
        else if (sec == 2 && key[0] == '/' && oz_rule_cnt__ < OZ_MAX_RULES)
        {
            usize klen = strlen(key);
            if (klen >= sizeof(oz_rules__[0].path_))
                continue;
            struct oz_rule *r = &oz_rules__[oz_rule_cnt__];
            memset(r, 0, sizeof(*r));
            memcpy(r->path_, key, klen + 1U);
            r->is_prefix_ = (klen > 1 && key[klen - 1] == '/');
            char *pipe = oz_find_ch(val, '|');
            if (pipe)
            {
                *pipe = '\0';
                char *meta = oz_trim_span(pipe + 1);
                if (is_elf_case_prefix(meta, "sha256:"))
                    r->has_hash_ = oz_parse_sha256_hex(oz_trim_span(meta + 7), r->sha256_);
            }
            oz_parse_pledge_list(val, &r->apply_pledge_, &r->pledge_mask_);
            oz_rule_cnt__++;
        }
    }
}
static bool oz_refresh_policy(bool *out_enabled, bool *out_allow_unpriv, bool *out_req_hash)
{
    if (cur_task && cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
    {
        irq_flags_t cflags;
        spin_lock_irqsave(&posix_cache_lock__, &cflags);
        bool loaded = oz_loaded__;
        if (loaded)
        {
            *out_enabled = oz_subsys_enabled__;
            *out_allow_unpriv = oz_allow_unpriv__;
            *out_req_hash = oz_require_hash__;
        }
        spin_unlock_irqrestore(&posix_cache_lock__, cflags);
        return loaded;
    }
    const char *ini_path = "/System/Configuration/posix.ini";
    struct stat ini_st;
    if (!is_elf_ancestors_trusted(ini_path) ||
        !is_elf_root_safe_node(ini_path, false, &ini_st) ||
        ini_st.size_ == 0 || ini_st.size_ >= OZ_INI_MAX_BYTES)
        return false;
    irq_flags_t flags;
    spin_lock_irqsave(&posix_cache_lock__, &flags);
    bool hit = (oz_loaded__ && oz_ini_mtime__ == ini_st.mtime_ && oz_ini_size__ == ini_st.size_);
    if (hit)
    {
        *out_enabled = oz_subsys_enabled__;
        *out_allow_unpriv = oz_allow_unpriv__;
        *out_req_hash = oz_require_hash__;
        spin_unlock_irqrestore(&posix_cache_lock__, flags);
        return true;
    }
    spin_unlock_irqrestore(&posix_cache_lock__, flags);
    usize cap = (usize)ini_st.size_ + 1U;
    char *raw = (char *)malloc_kern(cap);
    if (!raw)
        return false;
    int fd = vfs__open(ini_path, 0);
    if (fd < 0)
    {
        mfree_kern(raw);
        return false;
    }
    u32 total = 0;
    while (total < ini_st.size_)
    {
        int r = vfs__read(fd, (u8 *)(raw + total), (int)(ini_st.size_ - total));
        if (r <= 0)
            break;
        total += (u32)r;
    }
    vfs__close(fd);
    raw[total] = '\0';
    spin_lock_irqsave(&posix_cache_lock__, &flags);
    if (!oz_loaded__ || oz_ini_mtime__ != ini_st.mtime_ || oz_ini_size__ != ini_st.size_)
    {
        oz_parse_ini_locked(raw);
        oz_ini_mtime__ = ini_st.mtime_;
        oz_ini_size__ = ini_st.size_;
        oz_loaded__ = true;
    }
    *out_enabled = oz_subsys_enabled__;
    *out_allow_unpriv = oz_allow_unpriv__;
    *out_req_hash = oz_require_hash__;
    spin_unlock_irqrestore(&posix_cache_lock__, flags);
    mfree_kern(raw);
    return true;
}
static bool oz_hash_eq(const u8 a[32], const u8 b[32])
{
    u8 diff = 0;
    for (int i = 0; i < 32; i++)
        diff |= (u8)(a[i] ^ b[i]);
    return diff == 0;
}
static bool oz_verify_sha256(const char *safe_exec_path, const struct stat *bst, const u8 expected[32])
{
    u8 digest[32];
    bool cached = false;
    if (bst->st_ino_ != 0)
    {
        irq_flags_t hflags;
        spin_lock_irqsave(&oz_hash_lock__, &hflags);
        for (int i = 0; i < OZ_HASH_CACHE_CAP; i++)
        {
            struct oz_hash_entry *e = &oz_hash_cache__[i];
            if (e->valid_ && e->dev_ == bst->st_dev_ && e->ino_ == bst->st_ino_ &&
                e->size_ == bst->size_ && e->mtime_ == bst->mtime_)
            {
                memcpy(digest, e->sha256_, 32);
                cached = true;
                break;
            }
        }
        spin_unlock_irqrestore(&oz_hash_lock__, hflags);
        if (cached)
            return oz_hash_eq(digest, expected);
    }
    int fd = vfs__open(safe_exec_path, 0);
    if (fd < 0)
        return false;
    u8 stack_buf[1024];
    usize io_cap = 65536;
    u8 *heap_buf = (u8 *)malloc_kern(io_cap);
    u8 *io_buf = heap_buf ? heap_buf : stack_buf;
    if (!heap_buf)
        io_cap = sizeof(stack_buf);
    struct sha256_ctx ctx;
    sha256__init(&ctx);
    u32 hashed = 0;
    for (;;)
    {
        int r = vfs__read(fd, io_buf, (int)io_cap);
        if (r < 0)
        {
            vfs__close(fd);
            if (heap_buf)
                mfree_kern(heap_buf);
            return false;
        }
        if (r == 0)
            break;
        sha256__update(&ctx, io_buf, (u32)r);
        hashed += (u32)r;
    }
    vfs__close(fd);
    if (heap_buf)
        mfree_kern(heap_buf);
    if (hashed != bst->size_)
        return false;
    sha256__final(&ctx, digest);
    if (bst->st_ino_ != 0)
    {
        irq_flags_t hflags;
        spin_lock_irqsave(&oz_hash_lock__, &hflags);
        int slot = oz_hash_next__ % OZ_HASH_CACHE_CAP;
        oz_hash_next__++;
        oz_hash_cache__[slot].valid_ = true;
        oz_hash_cache__[slot].dev_ = bst->st_dev_;
        oz_hash_cache__[slot].ino_ = bst->st_ino_;
        oz_hash_cache__[slot].size_ = bst->size_;
        oz_hash_cache__[slot].mtime_ = bst->mtime_;
        memcpy(oz_hash_cache__[slot].sha256_, digest, 32);
        spin_unlock_irqrestore(&oz_hash_lock__, hflags);
    }
    return oz_hash_eq(digest, expected);
}
void elf__apply_setuid_and_posix(struct task *t, struct task *cred_src, const char *path)
{
    if (cred_src && t != cred_src)
    {
        t->uid_ = cred_src->uid_;
        t->gid_ = cred_src->gid_;
        t->egid_ = cred_src->egid_;
        t->sgid_ = cred_src->sgid_;
        t->euid_ = cred_src->euid_;
        t->suid_ = (cred_src->euid_ == 0) ? cred_src->suid_ : cred_src->euid_;
        t->sid_ = cred_src->sid_;
        t->pgid_ = cred_src->pgid_;
        t->ngroups_ = cred_src->ngroups_;
        for (int gi = 0; gi < 16; gi++)
            t->groups_[gi] = cred_src->groups_[gi];
        strncpy(t->root_dir_, cred_src->root_dir_, 255);
        t->root_dir_[255] = '\0';
        strncpy(t->username_, cred_src->username_, 31);
        t->username_[31] = '\0';
        t->umask_ = cred_src->umask_;
        t->is_pledge_active_ = cred_src->is_pledge_active_;
        t->pledge_flags_ = cred_src->pledge_flags_;
        t->is_unveil_active_ = cred_src->is_unveil_active_;
        t->is_unveil_locked_ = cred_src->is_unveil_locked_;
        t->unveil_count_ = cred_src->unveil_count_;
        if (cred_src->unveil_paths_)
        {
            if (!t->unveil_paths_)
                t->unveil_paths_ = (char (*)[256])malloc_kern(16 * 256);
            if (t->unveil_paths_)
            {
                for (int i = 0; i < 16; i++)
                {
                    strncpy(t->unveil_paths_[i], cred_src->unveil_paths_[i], 255);
                    t->unveil_paths_[i][255] = '\0';
                    t->unveil_perms_[i] = cred_src->unveil_perms_[i];
                }
            }
        }
        else
        {
            for (int i = 0; i < 16; i++)
                t->unveil_perms_[i] = cred_src->unveil_perms_[i];
        }
    }
    char safe_exec_path[256];
    const char *cur_cwd = vfs__fetch_cur_cwd();
    vfs__norm_task_path(path, (cur_cwd && cur_cwd[0]) ? cur_cwd : "/", safe_exec_path, (int)sizeof(safe_exec_path));
    struct stat st;
    if (vfs__stat(safe_exec_path, &st) == 0 &&
        can_elf_honor_setuid(t, safe_exec_path, &st))
    {
        t->euid_ = (int)st.uid_;
        t->suid_ = (int)st.uid_;
    }
    else
    {
        t->suid_ = t->euid_;
        t->sgid_ = t->egid_;
    }
    if (t->pid_ == 1)
    {
        t->uid_ = 0;
        t->gid_ = 0;
        t->egid_ = 0;
        t->sgid_ = 0;
        t->euid_ = 0;
        t->suid_ = 0;
        t->sid_ = 1;
        t->pgid_ = 1;
        strcpy(t->username_, "root");
        strcpy(t->cwd_, "/");
        t->umask_ = 022U;
    }
    bool is_root_exec = (t->euid_ == 0);
    bool enabled = false;
    bool allow_unpriv = false;
    bool req_hash = true;
    if (!oz_refresh_policy(&enabled, &allow_unpriv, &req_hash) || !enabled)
    {
        t->is_posix_oz_ = 0;
        t->is_posix_allowed_ = is_root_exec ? 1 : 0;
        return;
    }
    bool is_allowed = is_root_exec || allow_unpriv;
    bool is_oz = false;
    struct stat bst;
    if (is_elf_trusted_sys_bin(safe_exec_path, &bst))
    {
        struct oz_rule match;
        bool found_rule = false;
        irq_flags_t flags;
        spin_lock_irqsave(&posix_cache_lock__, &flags);
        for (int i = 0; i < oz_rule_cnt__; i++)
        {
            if (oz_rules__[i].is_prefix_)
            {
                if (!req_hash && is_elf_case_prefix(safe_exec_path, oz_rules__[i].path_))
                {
                    match = oz_rules__[i];
                    found_rule = true;
                    break;
                }
            }
            else if (is_elf_case_eq(safe_exec_path, oz_rules__[i].path_))
            {
                match = oz_rules__[i];
                found_rule = true;
                break;
            }
        }
        spin_unlock_irqrestore(&posix_cache_lock__, flags);
        if (found_rule)
        {
            bool hash_ok = true;
            if (match.has_hash_)
                hash_ok = oz_verify_sha256(safe_exec_path, &bst, match.sha256_);
            else if (req_hash)
                hash_ok = false;
            if (match.has_hash_ && !hash_ok)
            {
                // Pin mismatch indicates a tampered /System/ binary: deny POSIX and zero all pledges.
                serial__puts("\nsecurity: omission_zone sha256 mismatch for ");
                serial__puts(safe_exec_path);
                serial__puts("\n");
                is_allowed = false;
                t->is_pledge_active_ = 1;
                t->pledge_flags_ = 0;
            }
            else if (!hash_ok)
            {
                is_allowed = is_root_exec;
            }
            else
            {
                is_oz = true;
                is_allowed = true;
                if (match.apply_pledge_)
                {
                    if (!t->is_pledge_active_)
                    {
                        t->is_pledge_active_ = 1;
                        t->pledge_flags_ = match.pledge_mask_;
                    }
                    else
                    {
                        t->pledge_flags_ &= match.pledge_mask_;
                    }
                }
            }
        }
    }
    t->is_posix_oz_ = is_oz ? 1 : 0;
    t->is_posix_allowed_ = is_allowed ? 1 : 0;
}
void elf__refresh_posix_perm(struct task *t)
{
    if (!t)
        return;
    if (!t->is_ring3_ || t->euid_ == 0)
    {
        t->is_posix_allowed_ = 1;
        return;
    }
    bool enabled = false;
    bool allow_unpriv = false;
    bool req_hash = true;
    if (!oz_refresh_policy(&enabled, &allow_unpriv, &req_hash) || !enabled)
    {
        t->is_posix_allowed_ = 0;
        return;
    }
    t->is_posix_allowed_ = (allow_unpriv || t->is_posix_oz_) ? 1 : 0;
}

// end