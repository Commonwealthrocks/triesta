// elf_security.c
// last updated: 01/12/2026
#include "elf_internal.h"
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
void elf__check_setuid_stat(const char *path, const struct stat *st_opt, bool has_stat, const struct task *cred, int *out_euid, int *out_suid, bool *out_secure)
{
    int uid = cred ? cred->uid_ : 0;
    int euid = cred ? cred->euid_ : 0;
    int suid = cred ? cred->suid_ : 0;
    char safe_exec_path[256];
    const char *cur_cwd = vfs__fetch_cur_cwd();
    vfs__norm_task_path(path, (cur_cwd && cur_cwd[0]) ? cur_cwd : "/", safe_exec_path, (int)sizeof(safe_exec_path));
    struct stat st;
    bool ok_stat = false;
    if (has_stat && st_opt)
    {
        st = *st_opt;
        ok_stat = true;
    }
    else if (!has_stat && vfs__stat(safe_exec_path, &st) == 0)
    {
        ok_stat = true;
    }
    if (ok_stat && can_elf_honor_setuid(cred, safe_exec_path, &st))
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
        is_elf_case_prefix(safe_exec_path, "/system/libraries/gnu_binutils/") ||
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
#define OZ_MAX_RULES 512
#define OZ_MAX_PATHS 64
#define OZ_HASH_CACHE_CAP 128
#define OZ_INI_MAX_BYTES 131072U
struct oz_rule
{
    char path_[160];
    bool is_prefix_;
    bool has_hash_;
    bool apply_pledge_;
    u32 pledge_mask_;
    u8 sha256_[32];
};
struct oz_policy_state
{
    bool enabled_;
    bool allow_unpriv_;
    bool req_hash_;
    int rule_cnt_;
    struct oz_rule rules_[OZ_MAX_RULES];
    int path_cnt_;
    char path_pfx_[OZ_MAX_PATHS][64];
    char path_tgt_[OZ_MAX_PATHS][128];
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
static struct oz_policy_state oz_active__;
static bool oz_loaded__ = false;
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
        else
        {
            ini__set_diag(diag, line, "unknown pledge promise: ", tok);
            *p = save;
            return -err_inval;
        }
        *p = save;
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
        bool bval = false;
        if (ini__case_eq(key, "enabled"))
        {
            if (!ini__parse_bool(val, &bval))
            {
                ini__set_diag(diag, line, "invalid boolean for 'enabled': ", val);
                return -err_inval;
            }
            st->enabled_ = bval;
            return 0;
        }
        if (ini__case_eq(key, "allow_unprivileged"))
        {
            if (!ini__parse_bool(val, &bval))
            {
                ini__set_diag(diag, line, "invalid boolean for 'allow_unprivileged': ", val);
                return -err_inval;
            }
            st->allow_unpriv_ = bval;
            return 0;
        }
        if (ini__case_eq(key, "require_hash"))
        {
            if (!ini__parse_bool(val, &bval))
            {
                ini__set_diag(diag, line, "invalid boolean for 'require_hash': ", val);
                return -err_inval;
            }
            st->req_hash_ = bval;
            return 0;
        }
        if (ini__case_eq(key, "virtual_root") || ini__case_eq(key, "path_translation"))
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
            if (!is_elf_case_prefix(meta, "sha256:") || !oz_parse_sha256_hex(oz_trim_span(meta + 7), r.sha256_))
            {
                ini__set_diag(diag, line, "invalid omission_zone sha256 pin", 0);
                return -err_inval;
            }
            r.has_hash_ = true;
        }
        int prc = oz_parse_pledge_list(vbuf, &r.apply_pledge_, &r.pledge_mask_, diag, line);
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
    out_st->enabled_ = true;
    out_st->allow_unpriv_ = false;
    out_st->req_hash_ = true;
    const char *ini_path = "/System/Configuration/posix.ini";
    struct stat ini_st;
    if (!is_elf_ancestors_trusted(ini_path) || !is_elf_root_safe_node(ini_path, false, &ini_st))
    {
        ini__set_diag(out_diag, 0, "posix.ini missing or unsafe ownership/permissions", 0);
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
    int fd = vfs__open(ini_path, 0);
    if (fd < 0)
    {
        mfree_kern(raw);
        ini__set_diag(out_diag, 0, "failed opening posix.ini", 0);
        return -err_io;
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
    int rc = ini__parse(raw, true, oz_ini_cb, out_st, out_diag);
    mfree_kern(raw);
    return rc;
}
void posix__init_policy(void)
{
    struct oz_policy_state *tmp = (struct oz_policy_state *)malloc_kern(sizeof(*tmp));
    if (!tmp)
        return;
    struct ini_diag diag;
    int rc = oz_load_from_disk(tmp, &diag);
    irq_flags_t flags;
    spin_lock_irqsave(&posix_cache_lock__, &flags);
    if (rc == 0)
    {
        oz_active__ = *tmp;
    }
    else
    {
        memset(&oz_active__, 0, sizeof(oz_active__));
        oz_active__.enabled_ = true;
        oz_active__.allow_unpriv_ = false;
        oz_active__.req_hash_ = true;
        serial__puts("\nkernel: posix.ini:");
        serial__put_dec((u64)diag.line_);
        serial__puts(": error: ");
        serial__puts(diag.msg_);
        serial__puts(" (strict fail closed defaults active)\n");
    }
    oz_loaded__ = true;
    int pcnt = oz_active__.path_cnt_;
    spin_unlock_irqrestore(&posix_cache_lock__, flags);
    if (rc == 0 && pcnt > 0)
        path__set_posix_aliases(tmp->path_pfx_, tmp->path_tgt_, pcnt);
    mfree_kern(tmp);
}
static bool oz_refresh_policy(bool *out_enabled, bool *out_allow_unpriv, bool *out_req_hash)
{
    if (!__atomic_load_n(&oz_loaded__, __ATOMIC_ACQUIRE))
        posix__init_policy();
    irq_flags_t flags;
    spin_lock_irqsave(&posix_cache_lock__, &flags);
    bool loaded = oz_loaded__;
    if (loaded)
    {
        *out_enabled = oz_active__.enabled_;
        *out_allow_unpriv = oz_active__.allow_unpriv_;
        *out_req_hash = oz_active__.req_hash_;
    }
    spin_unlock_irqrestore(&posix_cache_lock__, flags);
    return loaded;
}
void posix__fetch_policy_summary(bool *out_enabled, bool *out_allow_unpriv, bool *out_req_hash)
{
    bool en = true;
    bool allow = false;
    bool req = true;
    oz_refresh_policy(&en, &allow, &req);
    if (out_enabled)
        *out_enabled = en;
    if (out_allow_unpriv)
        *out_allow_unpriv = allow;
    if (out_req_hash)
        *out_req_hash = req;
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
void elf__apply_setuid_and_posix_stat(struct task *t, struct task *cred_src, const char *path, const struct stat *st_opt, bool has_stat)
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
    bool ok_stat = false;
    if (has_stat && st_opt)
    {
        st = *st_opt;
        ok_stat = true;
    }
    else if (!has_stat && vfs__stat(safe_exec_path, &st) == 0)
    {
        ok_stat = true;
    }
    if (ok_stat && can_elf_honor_setuid(t, safe_exec_path, &st))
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
        for (int i = 0; i < oz_active__.rule_cnt_; i++)
        {
            if (oz_active__.rules_[i].is_prefix_)
            {
                if (!req_hash && is_elf_case_prefix(safe_exec_path, oz_active__.rules_[i].path_))
                {
                    match = oz_active__.rules_[i];
                    found_rule = true;
                    break;
                }
            }
            else if (is_elf_case_eq(safe_exec_path, oz_active__.rules_[i].path_))
            {
                match = oz_active__.rules_[i];
                found_rule = true;
                break;
            }
        }
        spin_unlock_irqrestore(&posix_cache_lock__, flags);
        if (!found_rule && is_elf_case_prefix(safe_exec_path, "/system/commands/"))
        {
            usize slen = strlen(safe_exec_path);
            if (slen > 0 && slen + 5 < sizeof(safe_exec_path) &&
                !(slen >= 4 && is_elf_case_eq(safe_exec_path + slen - 4, ".elf")))
            {
                char elf_alias[256];
                memcpy(elf_alias, safe_exec_path, slen);
                memcpy(elf_alias + slen, ".elf", 5);
                struct stat elf_st;
                if (bst.st_ino_ != 0 && vfs__stat(elf_alias, &elf_st) == 0 && elf_st.st_ino_ == bst.st_ino_)
                {
                    spin_lock_irqsave(&posix_cache_lock__, &flags);
                    for (int i = 0; i < oz_active__.rule_cnt_; i++)
                    {
                        if (!oz_active__.rules_[i].is_prefix_ &&
                            is_elf_case_eq(elf_alias, oz_active__.rules_[i].path_))
                        {
                            match = oz_active__.rules_[i];
                            found_rule = true;
                            break;
                        }
                    }
                    spin_unlock_irqrestore(&posix_cache_lock__, flags);
                }
            }
        }
        if (found_rule)
        {
            bool hash_ok = true;
            if (match.has_hash_)
                hash_ok = oz_verify_sha256(safe_exec_path, &bst, match.sha256_);
            else if (req_hash)
                hash_ok = false;
            if (match.has_hash_ && !hash_ok)
            {
                serial__puts("\nsecurity: omission_zone SHA-256 mismatch for ");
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
        if (!__atomic_load_n(&oz_loaded__, __ATOMIC_ACQUIRE))
            posix__init_policy();
        irq_flags_t f;
        spin_lock_irqsave(&posix_cache_lock__, &f);
        res.ok_ = 1U;
        res.rule_cnt_ = (u32)oz_active__.rule_cnt_;
        res.enabled_ = oz_active__.enabled_ ? 1U : 0U;
        res.allow_unpriv_ = oz_active__.allow_unpriv_ ? 1U : 0U;
        res.req_hash_ = oz_active__.req_hash_ ? 1U : 0U;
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
        res.enabled_ = tmp->enabled_ ? 1U : 0U;
        res.allow_unpriv_ = tmp->allow_unpriv_ ? 1U : 0U;
        res.req_hash_ = tmp->req_hash_ ? 1U : 0U;
        res.tz_offset_ = sys_tz_offset__;
        if (op == POSIX_CTRL_RELOAD)
        {
            irq_flags_t f;
            spin_lock_irqsave(&posix_cache_lock__, &f);
            oz_active__ = *tmp;
            oz_loaded__ = true;
            int pcnt = oz_active__.path_cnt_;
            spin_unlock_irqrestore(&posix_cache_lock__, f);
            if (pcnt > 0)
                path__set_posix_aliases(tmp->path_pfx_, tmp->path_tgt_, pcnt);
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