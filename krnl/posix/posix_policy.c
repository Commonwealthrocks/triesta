// posix_policy.c
// last updated: 26/12/2026
#include "exec/elf_internal.h"
#include "core/serial.h"
#include "crypto/random.h"
#include "security/sandbox.h"
#include "dlib/ini.h"
#include "dlib/string.h"
#include "fs/path_handler.h"
#include "mm/heap.h"
#include "posix/errno.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
extern struct task *task_queue__;
extern smp_spinlock_t global_task_lock__;
#define OZ_MAX_RULES 16384
#define OZ_MAX_PATHS 64
#define OZ_HASH_CACHE_CAP 128
#define OZ_INI_MAX_BYTES 1048576U
struct oz_rule
{
    char path_[160];
    bool is_prefix_;
    bool has_hash_;
    bool is_apply_pledge_;
    u32 pledge_mask_;
    u8 sha256_[32];
};
struct oz_policy_state
{
    bool is_enabled_;
    bool is_allow_unpriv_;
    bool is_req_hash_;
    int rule_cnt_;
    int rule_cap_;
    struct oz_rule *rules_;
    int path_cnt_;
    char path_pfx_[OZ_MAX_PATHS][64];
    char path_tgt_[OZ_MAX_PATHS][128];
};
struct oz_hash_entry
{
    bool is_valid_;
    u32 dev_;
    u32 ino_;
    u32 size_;
    u32 mtime_;
    u8 sha256_[32];
};
static struct oz_policy_state oz_active__;
static bool is_oz_loaded__ = false;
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
static bool is_oz_sha256_hex(const char *s, u8 out[32])
{
    if (!s)
        return false;
    for (int i = 0; i < 32; i++)
    {
        int hi = oz_hex_nibble(s[i * 2]);
        if (hi < 0)
            return false;
        int lo = oz_hex_nibble(s[i * 2 + 1]);
        if (lo < 0)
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
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n'))
        s[--len] = '\0';
    return s;
}
static int oz_parse_pledge_list(char *spec, bool *out_apply, u32 *out_mask, struct ini_diag *diag, int line)
{
    *out_apply = false;
    *out_mask = 0;
    spec = oz_trim_span(spec);
    if (!spec[0])
    {
        ini__set_diag(diag, line, "empty omission_zone pledge list", 0);
        return -err_inval;
    }
    if (is_elf_case_eq(spec, "unrestricted") || is_elf_case_eq(spec, "all"))
        return 0;
    u32 mask = 0;
    if (sandbox__parse_pledge_tokens(spec, true, &mask) != 0)
    {
        ini__set_diag(diag, line, "unknown pledge promise in list", 0);
        return -err_inval;
    }
    if (mask == 0)
    {
        ini__set_diag(diag, line, "omission_zone rule missing pledge tokens", 0);
        return -err_inval;
    }
    *out_apply = true;
    *out_mask = mask;
    return 0;
}
static int oz_ini_cb(void *vctx, int line, const char *sec, const char *key, const char *val, struct ini_diag *diag)
{
    struct oz_policy_state *st = (struct oz_policy_state *)vctx;
    if (ini__case_eq(sec, "subsystem"))
    {
        bool is_bval = false;
        if (ini__case_eq(key, "enabled"))
        {
            if (!ini__parse_bool(val, &is_bval))
            {
                ini__set_diag(diag, line, "invalid boolean for 'enabled': ", val);
                return -err_inval;
            }
            st->is_enabled_ = is_bval;
            return 0;
        }
        if (ini__case_eq(key, "allow_unprivileged"))
        {
            if (!ini__parse_bool(val, &is_bval))
            {
                ini__set_diag(diag, line, "invalid boolean for 'allow_unprivileged': ", val);
                return -err_inval;
            }
            st->is_allow_unpriv_ = is_bval;
            return 0;
        }
        if (ini__case_eq(key, "require_hash"))
        {
            if (!ini__parse_bool(val, &is_bval))
            {
                ini__set_diag(diag, line, "invalid boolean for 'require_hash': ", val);
                return -err_inval;
            }
            st->is_req_hash_ = is_bval;
            return 0;
        }
        if (ini__case_eq(key, "virtual_root"))
        {
            if (!val[0])
            {
                ini__set_diag(diag, line, "empty value for key: ", key);
                return -err_inval;
            }
            return 0;
        }
        ini__set_diag(diag, line, "unknown [subsystem] key: ", key);
        return -err_inval;
    }
    if (ini__case_eq(sec, "omission_zone"))
    {
        if (key[0] != '/')
        {
            ini__set_diag(diag, line, "omission_zone path must start with '/': ", key);
            return -err_inval;
        }
        usize klen = strlen(key);
        if (klen >= sizeof(st->rules_[0].path_))
        {
            ini__set_diag(diag, line, "omission_zone path too long: ", key);
            return -err_inval;
        }
        if (st->rule_cnt_ >= OZ_MAX_RULES)
        {
            ini__set_diag(diag, line, "omission_zone rule count exceeds limit", 0);
            return -err_inval;
        }
        if (st->rule_cnt_ >= st->rule_cap_)
        {
            int new_cap = (st->rule_cap_ > 0) ? (st->rule_cap_ * 2) : 256;
            if (new_cap > OZ_MAX_RULES)
                new_cap = OZ_MAX_RULES;
            struct oz_rule *nr = (struct oz_rule *)malloc_kern((usize)new_cap * sizeof(struct oz_rule));
            if (!nr)
            {
                ini__set_diag(diag, line, "out of kernel memory growing omission_zone rules", 0);
                return -err_nomem;
            }
            if (st->rules_ && st->rule_cnt_ > 0)
                memcpy(nr, st->rules_, (usize)st->rule_cnt_ * sizeof(struct oz_rule));
            if (st->rules_)
                mfree_kern(st->rules_);
            st->rules_ = nr;
            st->rule_cap_ = new_cap;
        }
        char vbuf[256];
        if (strlen(val) >= sizeof(vbuf))
        {
            ini__set_diag(diag, line, "omission_zone rule value too long", 0);
            return -err_inval;
        }
        strncpy(vbuf, val, sizeof(vbuf) - 1);
        vbuf[sizeof(vbuf) - 1] = '\0';
        struct oz_rule r;
        memset(&r, 0, sizeof(r));
        memcpy(r.path_, key, klen + 1U);
        r.is_prefix_ = (klen > 1 && key[klen - 1] == '/');
        char *pipe = oz_find_ch(vbuf, '|');
        if (pipe)
        {
            *pipe = '\0';
            char *meta = oz_trim_span(pipe + 1);
            if (!is_elf_case_prefix(meta, "sha256:") || !is_oz_sha256_hex(oz_trim_span(meta + 7), r.sha256_))
            {
                ini__set_diag(diag, line, "invalid omission_zone sha256 pin", 0);
                return -err_inval;
            }
            r.has_hash_ = true;
        }
        int prc = oz_parse_pledge_list(vbuf, &r.is_apply_pledge_, &r.pledge_mask_, diag, line);
        if (prc != 0)
            return prc;
        st->rules_[st->rule_cnt_++] = r;
        return 0;
    }
    if (ini__case_eq(sec, "paths"))
    {
        if (key[0] != '/' || val[0] != '/')
        {
            ini__set_diag(diag, line, "[paths] entries must map '/src=/dst'", 0);
            return -err_inval;
        }
        if (strlen(key) >= 64 || strlen(val) >= 128)
        {
            ini__set_diag(diag, line, "[paths] mapping exceeds max length", 0);
            return -err_inval;
        }
        if (st->path_cnt_ < OZ_MAX_PATHS)
        {
            int idx = st->path_cnt_++;
            strncpy(st->path_pfx_[idx], key, 63);
            st->path_pfx_[idx][63] = '\0';
            strncpy(st->path_tgt_[idx], val, 127);
            st->path_tgt_[idx][127] = '\0';
        }
        return 0;
    }
    ini__set_diag(diag, line, "unknown section in posix.ini: ", sec);
    return -err_inval;
}
static int oz_load_from_disk(struct oz_policy_state *out_st, struct ini_diag *out_diag)
{
    memset(out_st, 0, sizeof(*out_st));
    out_st->is_enabled_ = true;
    out_st->is_allow_unpriv_ = false;
    out_st->is_req_hash_ = true;
    const char *ini_path = "/System/Configuration/posix.ini";
    struct stat ini_st;
    if (!is_elf_ancestors_trusted(ini_path) || !is_elf_root_safe_node(ini_path, false, &ini_st))
    {
        ini__set_diag(out_diag, 0, "posix.ini missing or unsafe ownership / permissions", 0);
        return -err_acces;
    }
    if (ini_st.size_ == 0 || ini_st.size_ >= OZ_INI_MAX_BYTES)
    {
        ini__set_diag(out_diag, 0, "posix.ini empty or oversized", 0);
        return -err_inval;
    }
    usize cap = (usize)ini_st.size_ + 1U;
    char *raw = (char *)malloc_kern(cap);
    if (!raw)
    {
        ini__set_diag(out_diag, 0, "out of kernel memory reading posix.ini", 0);
        return -err_nomem;
    }
    struct vfs_node *node = vfs__open_node_abs(ini_path, 0);
    if (!node)
    {
        mfree_kern(raw);
        ini__set_diag(out_diag, 0, "failed opening posix.ini", 0);
        return -err_io;
    }
    u32 total = 0;
    while (total < ini_st.size_)
    {
        int r = vfs__node_pread(node, (u64)total, (u8 *)(raw + total), (int)(ini_st.size_ - total));
        if (r <= 0)
            break;
        total += (u32)r;
    }
    vfs__rel_node(node);
    raw[total] = '\0';
    int rc = ini__parse(raw, true, oz_ini_cb, out_st, out_diag);
    mfree_kern(raw);
    if (rc != 0 && out_st->rules_)
    {
        mfree_kern(out_st->rules_);
        out_st->rules_ = 0;
        out_st->rule_cnt_ = 0;
        out_st->rule_cap_ = 0;
    }
    return rc;
}
void posix__init_policy(void)
{
    struct oz_policy_state *tmp = (struct oz_policy_state *)malloc_kern(sizeof(*tmp));
    if (!tmp)
        return;
    struct ini_diag diag;
    int rc = oz_load_from_disk(tmp, &diag);
    struct oz_rule *old_rules = 0;
    irq_flags_t flags;
    spin_lock_irqsave(&posix_cache_lock__, &flags);
    old_rules = oz_active__.rules_;
    if (rc == 0)
    {
        oz_active__ = *tmp;
    }
    else
    {
        memset(&oz_active__, 0, sizeof(oz_active__));
        oz_active__.is_enabled_ = true;
        oz_active__.is_allow_unpriv_ = false;
        oz_active__.is_req_hash_ = true;
        serial__puts("\nkernel: posix.ini:");
        serial__put_dec((u64)diag.line_);
        serial__puts(": error: ");
        serial__puts(diag.msg_);
        serial__puts(" (strict fail closed defaults active)\n");
    }
    is_oz_loaded__ = true;
    int pcnt = oz_active__.path_cnt_;
    spin_unlock_irqrestore(&posix_cache_lock__, flags);
    if (old_rules)
        mfree_kern(old_rules);
    if (rc == 0 && pcnt > 0)
        path__set_posix_aliases(tmp->path_pfx_, tmp->path_tgt_, pcnt);
    mfree_kern(tmp);
}
static bool is_oz_refresh_policy(bool *out_enabled, bool *out_allow_unpriv, bool *out_req_hash)
{
    if (!__atomic_load_n(&is_oz_loaded__, __ATOMIC_ACQUIRE))
        posix__init_policy();
    irq_flags_t flags;
    spin_lock_irqsave(&posix_cache_lock__, &flags);
    bool is_loaded = is_oz_loaded__;
    if (is_loaded)
    {
        *out_enabled = oz_active__.is_enabled_;
        *out_allow_unpriv = oz_active__.is_allow_unpriv_;
        *out_req_hash = oz_active__.is_req_hash_;
    }
    spin_unlock_irqrestore(&posix_cache_lock__, flags);
    return is_loaded;
}
void posix__fetch_policy_summary(bool *out_enabled, bool *out_allow_unpriv, bool *out_req_hash)
{
    bool is_en = true;
    bool is_allow = false;
    bool is_req = true;
    is_oz_refresh_policy(&is_en, &is_allow, &is_req);
    if (out_enabled)
        *out_enabled = is_en;
    if (out_allow_unpriv)
        *out_allow_unpriv = is_allow;
    if (out_req_hash)
        *out_req_hash = is_req;
}
static bool is_oz_hash_eq(const u8 a[32], const u8 b[32])
{
    u8 diff = 0;
    for (int i = 0; i < 32; i++)
        diff |= (u8)(a[i] ^ b[i]);
    return diff == 0;
}
void posix__hash_cache_inval_ino(u32 dev, u32 ino)
{
    if (!ino)
        return;
    irq_flags_t hflags;
    spin_lock_irqsave(&oz_hash_lock__, &hflags);
    for (int i = 0; i < OZ_HASH_CACHE_CAP; i++)
    {
        if (oz_hash_cache__[i].is_valid_ && oz_hash_cache__[i].dev_ == dev && oz_hash_cache__[i].ino_ == ino)
            oz_hash_cache__[i].is_valid_ = false;
    }
    spin_unlock_irqrestore(&oz_hash_lock__, hflags);
}
void posix__hash_cache_inval_dev(u32 dev)
{
    irq_flags_t hflags;
    spin_lock_irqsave(&oz_hash_lock__, &hflags);
    for (int i = 0; i < OZ_HASH_CACHE_CAP; i++)
    {
        if (oz_hash_cache__[i].is_valid_ && oz_hash_cache__[i].dev_ == dev)
            oz_hash_cache__[i].is_valid_ = false;
    }
    spin_unlock_irqrestore(&oz_hash_lock__, hflags);
}
static bool is_oz_sha256_verified(struct vfs_node *exe_node, const char *safe_exec_path, const struct stat *bst, const u8 expected[32])
{
    u8 digest[32];
    bool is_cached = false;
    if (bst->st_ino_ != 0)
    {
        irq_flags_t hflags;
        spin_lock_irqsave(&oz_hash_lock__, &hflags);
        for (int i = 0; i < OZ_HASH_CACHE_CAP; i++)
        {
            struct oz_hash_entry *e = &oz_hash_cache__[i];
            if (e->is_valid_ && e->dev_ == bst->st_dev_ && e->ino_ == bst->st_ino_ &&
                e->size_ == bst->size_ && e->mtime_ == bst->mtime_)
            {
                memcpy(digest, e->sha256_, 32);
                is_cached = true;
                break;
            }
        }
        spin_unlock_irqrestore(&oz_hash_lock__, hflags);
        if (is_cached)
            return is_oz_hash_eq(digest, expected);
    }
    bool is_owned = false;
    struct vfs_node *node = exe_node;
    if (!node)
    {
        node = vfs__open_node_abs(safe_exec_path, 0);
        if (!node)
            return false;
        is_owned = true;
    }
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
        int r = vfs__node_pread(node, (u64)hashed, io_buf, (int)io_cap);
        if (r < 0)
        {
            if (is_owned)
                vfs__rel_node(node);
            if (heap_buf)
                mfree_kern(heap_buf);
            return false;
        }
        if (r == 0)
            break;
        sha256__update(&ctx, io_buf, (u32)r);
        hashed += (u32)r;
    }
    if (is_owned)
        vfs__rel_node(node);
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
        oz_hash_cache__[slot].is_valid_ = true;
        oz_hash_cache__[slot].dev_ = bst->st_dev_;
        oz_hash_cache__[slot].ino_ = bst->st_ino_;
        oz_hash_cache__[slot].size_ = bst->size_;
        oz_hash_cache__[slot].mtime_ = bst->mtime_;
        memcpy(oz_hash_cache__[slot].sha256_, digest, 32);
        spin_unlock_irqrestore(&oz_hash_lock__, hflags);
    }
    return is_oz_hash_eq(digest, expected);
}
static bool is_oz_rule_match_locked(const struct oz_policy_state *pol, const char *safe_exec_path, bool is_req_hash, struct oz_rule *out_rule)
{
    if (!pol || !safe_exec_path || safe_exec_path[0] != '/')
        return false;
    for (int i = 0; i < pol->rule_cnt_; i++)
    {
        if (pol->rules_[i].is_prefix_)
        {
            if (!is_req_hash && is_elf_case_prefix(safe_exec_path, pol->rules_[i].path_))
            {
                if (out_rule)
                    *out_rule = pol->rules_[i];
                return true;
            }
        }
        else if (is_elf_case_eq(safe_exec_path, pol->rules_[i].path_))
        {
            if (out_rule)
                *out_rule = pol->rules_[i];
            return true;
        }
    }
    return false;
}
static bool is_oz_custom_bin_safe(const char *safe_exec_path, struct stat *out_st)
{
    if (!safe_exec_path || safe_exec_path[0] != '/')
        return false;
    if (cur_task && cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
        return false;
    if (!is_elf_ancestors_trusted(safe_exec_path))
        return false;
    struct stat lst;
    if (vfs__lstat(safe_exec_path, &lst) != 0 || (lst.mode_ & 0xF000U) == 0xA000U)
        return false;
    if (lst.is_dir_ || lst.uid_ != 0 || (lst.mode_ & 022U) != 0)
        return false;
    if (out_st)
        *out_st = lst;
    return true;
}
void elf__apply_setuid_and_posix_stat(struct task *t, struct task *cred_src, const char *path, struct vfs_node *exe_node, const struct stat *st_opt, bool has_stat)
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
        for (int gi = 0; gi < TASK_MAX_GROUPS; gi++)
            t->groups_[gi] = cred_src->groups_[gi];
        strncpy(t->root_dir_, cred_src->root_dir_, 255);
        t->root_dir_[255] = '\0';
        strncpy(t->username_, cred_src->username_, 31);
        t->username_[31] = '\0';
        t->umask_ = cred_src->umask_;
        (void)task__clone_unveil(t, cred_src);
    }
    // OpenBSD-like pledge names but the pledges are not OpenBSD t_true
    // which will fail on certain software like BSD-tar and OpenSSH
    // ps: fixed :)
    bool was_sandboxed = (cred_src && (cred_src->is_pledge_active_ || cred_src->is_unveil_active_ || (cred_src->root_dir_[0] == '/' && cred_src->root_dir_[1] != '\0')));
    if (cred_src && cred_src->has_exec_pledge_)
    {
        u32 next_flags = cred_src->exec_pledge_flags_;
        t->is_pledge_active_ = true;
        t->pledge_flags_ = next_flags;
        t->has_exec_pledge_ = false;
        t->exec_pledge_flags_ = 0;
    }
    else
    {
        t->is_pledge_active_ = false;
        t->pledge_flags_ = 0;
        t->has_exec_pledge_ = false;
        t->exec_pledge_flags_ = 0;
    }
    char safe_exec_path[256];
    safe_exec_path[0] = '\0';
    bool is_canon_ok = (path && vfs__resolve_canon(path, true, safe_exec_path, (int)sizeof(safe_exec_path)) == 0);
    struct stat st;
    bool is_ok_stat = false;
    if (is_canon_ok)
    {
        if (has_stat && st_opt)
        {
            st = *st_opt;
            is_ok_stat = true;
        }
        else if (!has_stat && vfs__stat_abs(safe_exec_path, &st) == 0)
        {
            is_ok_stat = true;
        }
    }
    if (!was_sandboxed && is_canon_ok && is_ok_stat && can_elf_honor_setuid(t, safe_exec_path, &st))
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
    bool is_enabled = false;
    bool is_allow_unpriv = false;
    bool is_req_hash = true;
    if (!is_oz_refresh_policy(&is_enabled, &is_allow_unpriv, &is_req_hash) || !is_enabled)
    {
        t->is_posix_oz_ = 0;
        t->is_posix_allowed_ = is_root_exec ? 1 : 0;
        return;
    }
    bool is_allowed = is_root_exec || is_allow_unpriv;
    bool is_oz = false;
    struct stat bst;
    bool is_bin_ok = is_canon_ok && (is_elf_trusted_sys_bin(safe_exec_path, &bst) || is_oz_custom_bin_safe(safe_exec_path, &bst));
    if (is_bin_ok)
    {
        struct oz_rule match;
        irq_flags_t flags;
        spin_lock_irqsave(&posix_cache_lock__, &flags);
        bool is_found = is_oz_rule_match_locked(&oz_active__, safe_exec_path, is_req_hash, &match);
        spin_unlock_irqrestore(&posix_cache_lock__, flags);
        if (is_found)
        {
            bool is_hash_ok = true;
            if (match.has_hash_)
                is_hash_ok = is_oz_sha256_verified(exe_node, safe_exec_path, &bst, match.sha256_);
            else if (is_req_hash)
                is_hash_ok = false;
            if (match.has_hash_ && !is_hash_ok)
            {
                serial__puts("\nsecurity: omission_zone SHA-256 mismatch for ");
                serial__puts(safe_exec_path);
                serial__puts("\n");
                is_allowed = false;
                t->is_pledge_active_ = 1;
                t->pledge_flags_ = 0;
                t->has_exec_pledge_ = true;
                t->exec_pledge_flags_ = 0;
            }
            else if (!is_hash_ok)
            {
                is_allowed = is_root_exec;
            }
            else
            {
                is_oz = true;
                is_allowed = true;
                if (match.is_apply_pledge_)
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
                    if (!t->has_exec_pledge_)
                    {
                        t->has_exec_pledge_ = true;
                        t->exec_pledge_flags_ = t->pledge_flags_;
                    }
                    else
                    {
                        t->exec_pledge_flags_ &= t->pledge_flags_;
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
    bool is_enabled = false;
    bool is_allow_unpriv = false;
    bool is_req_hash = true;
    if (!is_oz_refresh_policy(&is_enabled, &is_allow_unpriv, &is_req_hash) || !is_enabled)
    {
        t->is_posix_allowed_ = 0;
        return;
    }
    t->is_posix_allowed_ = (is_allow_unpriv || t->is_posix_oz_) ? 1 : 0;
}
static void oz_refresh_all_tasks(const struct oz_policy_state *pol)
{
    if (!pol)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&global_task_lock__, &flags);
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->is_ring3_)
            {
                if (curr->euid_ == 0)
                {
                    curr->is_posix_allowed_ = 1;
                }
                else if (!pol->is_enabled_)
                {
                    curr->is_posix_oz_ = 0;
                    curr->is_posix_allowed_ = 0;
                }
                else
                {
                    // never promote an unverified running task to oz on reload
                    bool is_still_oz = (curr->is_posix_oz_ != 0) && is_oz_rule_match_locked(pol, curr->exe_path_, pol->is_req_hash_, 0);
                    curr->is_posix_oz_ = is_still_oz ? 1 : 0;
                    curr->is_posix_allowed_ = (pol->is_allow_unpriv_ || is_still_oz) ? 1 : 0;
                }
            }
            curr = curr->global_next_;
        } while (curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, flags);
}
u64 sys_posix_ctrl_handler(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    int op = (int)arg1;
    void *user_out = (void *)arg2;
    if (!cur_task || !cur_task->is_ring3_)
        return (u64)-err_perm;
    if (op != POSIX_CTRL_STATUS && cur_task->euid_ != 0)
        return (u64)-err_perm;
    if (!user_out)
        return (u64)-err_fault;
    u32 user_sz = 0;
    if (uaccess__from_user(&user_sz, user_out, sizeof(user_sz)) != 0)
        return (u64)-err_fault;
    if (user_sz == 0)
        user_sz = (u32)sizeof(struct sys_posix_ctrl_res);
    if (user_sz < sizeof(u32) || user_sz > 4096U)
        return (u64)-err_inval;
    extern int sys_tz_offset__;
    extern int sys_time__reload_tz(struct ini_diag * out_diag, i32 * out_off);
    struct sys_posix_ctrl_res res;
    memset(&res, 0, sizeof(res));
    usize to_copy = (user_sz < sizeof(res)) ? user_sz : sizeof(res);
    res.size_ = (u32)to_copy;
    if (op == POSIX_CTRL_STATUS)
    {
        if (!__atomic_load_n(&is_oz_loaded__, __ATOMIC_ACQUIRE))
            posix__init_policy();
        irq_flags_t f;
        spin_lock_irqsave(&posix_cache_lock__, &f);
        res.ok_ = 1U;
        res.rule_cnt_ = (u32)oz_active__.rule_cnt_;
        res.enabled_ = oz_active__.is_enabled_ ? 1U : 0U;
        res.allow_unpriv_ = oz_active__.is_allow_unpriv_ ? 1U : 0U;
        res.req_hash_ = oz_active__.is_req_hash_ ? 1U : 0U;
        res.tz_offset_ = sys_tz_offset__;
        spin_unlock_irqrestore(&posix_cache_lock__, f);
        return (uaccess__to_user(user_out, &res, to_copy) != 0) ? (u64)-err_fault : 0ULL;
    }
    if (op == POSIX_CTRL_TZ_RELOAD)
    {
        struct ini_diag diag;
        i32 new_off = sys_tz_offset__;
        int rc = sys_time__reload_tz(&diag, &new_off);
        res.ok_ = (rc == 0) ? 1U : 0U;
        res.err_line_ = diag.line_;
        res.tz_offset_ = new_off;
        strncpy(res.err_msg_, diag.msg_, sizeof(res.err_msg_) - 1);
        return (uaccess__to_user(user_out, &res, to_copy) != 0) ? (u64)-err_fault : 0ULL;
    }
    if (op != POSIX_CTRL_CHECK && op != POSIX_CTRL_RELOAD)
        return (u64)-err_inval;
    struct oz_policy_state *tmp = (struct oz_policy_state *)malloc_kern(sizeof(*tmp));
    if (!tmp)
        return (u64)-err_nomem;
    struct ini_diag diag;
    int rc = oz_load_from_disk(tmp, &diag);
    if (rc == 0)
    {
        res.ok_ = 1U;
        res.rule_cnt_ = (u32)tmp->rule_cnt_;
        res.enabled_ = tmp->is_enabled_ ? 1U : 0U;
        res.allow_unpriv_ = tmp->is_allow_unpriv_ ? 1U : 0U;
        res.req_hash_ = tmp->is_req_hash_ ? 1U : 0U;
        res.tz_offset_ = sys_tz_offset__;
        if (op == POSIX_CTRL_RELOAD)
        {
            oz_refresh_all_tasks(tmp);
            irq_flags_t f;
            spin_lock_irqsave(&posix_cache_lock__, &f);
            struct oz_rule *old_rules = oz_active__.rules_;
            oz_active__ = *tmp;
            is_oz_loaded__ = true;
            int pcnt = oz_active__.path_cnt_;
            spin_unlock_irqrestore(&posix_cache_lock__, f);
            if (old_rules)
                mfree_kern(old_rules);
            if (pcnt > 0)
                path__set_posix_aliases(tmp->path_pfx_, tmp->path_tgt_, pcnt);
        }
        else if (tmp->rules_)
        {
            mfree_kern(tmp->rules_);
        }
    }
    else
    {
        res.ok_ = 0U;
        res.err_line_ = diag.line_;
        res.tz_offset_ = sys_tz_offset__;
        strncpy(res.err_msg_, diag.msg_, sizeof(res.err_msg_) - 1);
    }
    mfree_kern(tmp);
    return (uaccess__to_user(user_out, &res, to_copy) != 0) ? (u64)-err_fault : 0ULL;
}

// end