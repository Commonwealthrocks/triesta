// fuzz_perm.c
// last updated: 16/12/2026
#include "fuzz_common.h"
#include "types.h"
#include "core/task.h"
#include "crypto/random.h"
#include "dlib/ini.h"
#include "dlib/string.h"
#include "exec/elf_internal.h"
#include "fs/path_handler.h"
#include "fs/vfs.h"
#include "fs/vfs/vfs_internal.h"
#include "mm/heap.h"
#include "posix/errno.h"
#include "security/sandbox.h"
#include "syscalls/syscall.h"
#include "syscalls/uaccess.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>
u64 sys_setuid_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_setgid_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_setresuid_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_setresgid_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_getgroups_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_setgroups_handler(u64 arg1, u64 arg2, u64 arg3);
u64 sys_chroot_handler(u64 arg1, u64 arg2, u64 arg3);
void posix__init_policy(void);
void elf__apply_setuid_and_posix_stat(struct task *t, struct task *cred_src, const char *path, const struct stat *st_opt, bool has_stat);
void elf__check_setuid_stat(const char *path, const struct stat *st_opt, bool has_stat, const struct task *cred, int *out_euid, int *out_suid, bool *out_secure);
bool is_elf_unsafe_env(const char *kv);
smp_spinlock_t global_task_lock__ = SMP_SPINLOCK_INIT;
struct task *task_queue__ = NULL;
int sys_tz_offset__ = 0;
int sys_time__reload_tz(struct ini_diag *out_diag, i32 *out_off)
{
    if (out_diag)
        memset(out_diag, 0, sizeof(*out_diag));
    if (out_off)
        *out_off = 0;
    return 0;
}
static char fz_ini_data__[1024];
static u32 fz_ini_len__ = 0;
static bool fz_ini_safe__ = true;
static bool fz_drive_d__ = true;
static bool fz_tmp_nosuid__ = true;
static struct stat fz_dyn_stat__;
static const char *fz_dyn_path__ = "/System/Commands/app";
static struct vfs_mount fz_root_mnt__ = {.is_used_ = true, .drive_ = 0, .flags_ = 0, .mount_point_ = "/"};
static struct vfs_mount fz_tmp_mnt__ = {.is_used_ = true, .drive_ = 0, .flags_ = MNT_NOSUID, .mount_point_ = "/tmp"};
static struct vfs_mount fz_d_mnt__ = {.is_used_ = true, .drive_ = 1, .flags_ = 0, .mount_point_ = "/System/Drives/d"};
static const char fz_users_ini__[] = "[root]\nuid=0\n[Common]\nuid=1000\n[alice]\nuid=1001\n";
static u32 fz_abort_sigs__ = 0;
static int fz_open_kind__[8];
static u32 fz_open_pos__[8];
static char to_low(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}
int vfs__strcasecmp(const char *s1, const char *s2)
{
    while (*s1 && *s2)
    {
        char a = to_low(*s1++);
        char b = to_low(*s2++);
        if (a != b)
            return (u8)a - (u8)b;
    }
    return (u8)to_low(*s1) - (u8)to_low(*s2);
}
int vfs__strncasecmp(const char *s1, const char *s2, usize n)
{
    for (usize i = 0; i < n; i++)
    {
        char a = to_low(s1[i]);
        char b = to_low(s2[i]);
        if (a != b || a == '\0')
            return (u8)a - (u8)b;
    }
    return 0;
}
char *vfs__fetch_cur_cwd(void)
{
    if (cur_task && cur_task->cwd_[0])
        return cur_task->cwd_;
    static char fallback__[4] = "/";
    return fallback__;
}
int vfs__norm_task_path(const char *path, const char *cwd, char *out_path, int sz)
{
    int rc = path__norm_full(path, cwd, out_path, sz);
    if (rc < 0)
        return rc;
    if (cur_task && cur_task->is_ring3_ && cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
    {
        char joined[256];
        int rlen = (int)strlen(cur_task->root_dir_);
        while (rlen > 1 && cur_task->root_dir_[rlen - 1] == '/')
            rlen--;
        int i = 0;
        for (; i < rlen && i < 254; i++)
            joined[i] = cur_task->root_dir_[i];
        if (out_path[0] == '/' && out_path[1] == '\0')
        {
            joined[i] = '\0';
        }
        else
        {
            if (out_path[0] != '/' && i < 254)
                joined[i++] = '/';
            int j = 0;
            while (out_path[j] && i < 255)
                joined[i++] = out_path[j++];
            joined[i] = '\0';
        }
        strncpy(out_path, joined, (usize)(sz - 1));
        out_path[sz - 1] = '\0';
    }
    return 0;
}
int vfs__resolve_canon(const char *path, bool follow_last, char *out_path, int sz)
{
    (void)follow_last;
    return vfs__norm_task_path(path, vfs__fetch_cur_cwd(), out_path, sz);
}
struct vfs_mount *vfs__resolve_mount_ref(const char *path, const char **out_rel_path)
{
    return vfs__resolve_mount(path, out_rel_path);
}
void vfs__mount_dec_ref(struct vfs_mount *m)
{
    (void)m;
}
int vfs__resolve_drive(const char *label, char *out_mount, int cap)
{
    if (!label || !out_mount || cap < 2)
        return -err_inval;
    if (vfs__strcasecmp(label, "C:") == 0)
    {
        snprintf(out_mount, (size_t)cap, "/");
        return 0;
    }
    if (fz_drive_d__ && vfs__strcasecmp(label, "D:") == 0)
    {
        snprintf(out_mount, (size_t)cap, "/System/Drives/d");
        return 0;
    }
    return -err_noent;
}
int vfs__match_drive_for_path(const char *norm_path, char *out_label, int label_cap, const char **out_rel)
{
    if (!norm_path)
        return -err_inval;
    if (fz_drive_d__ && vfs__strncasecmp(norm_path, "/System/Drives/d", 16) == 0 &&
        (norm_path[16] == '\0' || norm_path[16] == '/'))
    {
        if (out_label && label_cap >= 3)
            snprintf(out_label, (size_t)label_cap, "D:");
        if (out_rel)
            *out_rel = norm_path + 16;
        return 0;
    }
    if (out_label && label_cap >= 3)
        snprintf(out_label, (size_t)label_cap, "C:");
    if (out_rel)
        *out_rel = norm_path;
    return 0;
}
struct vfs_mount *vfs__resolve_mount(const char *path, const char **out_rel_path)
{
    if (!path)
        return NULL;
    if (vfs__strncasecmp(path, "/tmp", 4) == 0 && (path[4] == '\0' || path[4] == '/'))
    {
        fz_tmp_mnt__.flags_ = fz_tmp_nosuid__ ? MNT_NOSUID : 0;
        if (out_rel_path)
            *out_rel_path = path + 4;
        return &fz_tmp_mnt__;
    }
    if (fz_drive_d__ && vfs__strncasecmp(path, "/System/Drives/d", 16) == 0 &&
        (path[16] == '\0' || path[16] == '/'))
    {
        if (out_rel_path)
            *out_rel_path = path + 16;
        return &fz_d_mnt__;
    }
    if (out_rel_path)
        *out_rel_path = path;
    return &fz_root_mnt__;
}
int vfs__stat_abs(const char *safe_path, struct stat *out_st)
{
    if (!safe_path || !out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(*out_st));
    if (vfs__strcasecmp(safe_path, "/System/Configuration/posix.ini") == 0)
    {
        out_st->size_ = fz_ini_len__;
        out_st->uid_ = fz_ini_safe__ ? 0U : 1000U;
        out_st->mode_ = fz_ini_safe__ ? 0100644U : 0100666U;
        out_st->st_dev_ = 1;
        out_st->st_ino_ = 10;
        return 0;
    }
    if (vfs__strcasecmp(safe_path, "/System/Configuration/users.ini") == 0)
    {
        out_st->size_ = (u32)(sizeof(fz_users_ini__) - 1);
        out_st->uid_ = 0;
        out_st->mode_ = 0100600U;
        out_st->st_dev_ = 1;
        out_st->st_ino_ = 11;
        return 0;
    }
    if (vfs__strcasecmp(safe_path, fz_dyn_path__) == 0)
    {
        *out_st = fz_dyn_stat__;
        return 0;
    }
    if (vfs__strcasecmp(safe_path, "/Users/root") == 0)
    {
        out_st->is_dir_ = 1;
        out_st->uid_ = 0;
        out_st->mode_ = 0040700U;
        out_st->st_ino_ = 20;
        return 0;
    }
    if (vfs__strcasecmp(safe_path, "/Users/Common") == 0)
    {
        out_st->is_dir_ = 1;
        out_st->uid_ = 1000;
        out_st->gid_ = 1000;
        out_st->mode_ = 0040700U;
        out_st->st_ino_ = 21;
        return 0;
    }
    if (vfs__strcasecmp(safe_path, "/Users/alice") == 0)
    {
        out_st->is_dir_ = 1;
        out_st->uid_ = 1001;
        out_st->gid_ = 1001;
        out_st->mode_ = 0040700U;
        out_st->st_ino_ = 22;
        return 0;
    }
    if (vfs__strcasecmp(safe_path, "/") == 0 ||
        vfs__strcasecmp(safe_path, "/System") == 0 ||
        vfs__strcasecmp(safe_path, "/System/Configuration") == 0 ||
        vfs__strcasecmp(safe_path, "/System/Commands") == 0 ||
        vfs__strcasecmp(safe_path, "/Users") == 0 ||
        vfs__strcasecmp(safe_path, "/tmp") == 0)
    {
        out_st->is_dir_ = 1;
        out_st->uid_ = 0;
        out_st->mode_ = (vfs__strcasecmp(safe_path, "/tmp") == 0) ? 0041777U : 0040755U;
        out_st->st_ino_ = 30;
        return 0;
    }
    return -err_noent;
}
int vfs__stat(const char *path, struct stat *out_st)
{
    char norm[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), norm, sizeof(norm));
    return vfs__stat_abs(norm, out_st);
}
int vfs__lstat(const char *path, struct stat *out_st)
{
    return vfs__stat(path, out_st);
}
int vfs__open(const char *path, int flags)
{
    (void)flags;
    char norm[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), norm, sizeof(norm));
    int kind = -1;
    if (vfs__strcasecmp(norm, "/System/Configuration/posix.ini") == 0)
        kind = 1;
    else if (vfs__strcasecmp(norm, fz_dyn_path__) == 0)
        kind = 2;
    else
        return -err_noent;
    for (int i = 0; i < 8; i++)
    {
        if (fz_open_kind__[i] == 0)
        {
            fz_open_kind__[i] = kind;
            fz_open_pos__[i] = 0;
            return i;
        }
    }
    return -err_mfile;
}
int vfs__read(int fd, u8 *buf, int count)
{
    if (fd < 0 || fd >= 8 || fz_open_kind__[fd] == 0 || !buf || count <= 0)
        return 0;
    if (fz_open_kind__[fd] == 1)
    {
        if (fz_open_pos__[fd] >= fz_ini_len__)
            return 0;
        u32 rem = fz_ini_len__ - fz_open_pos__[fd];
        u32 take = ((u32)count < rem) ? (u32)count : rem;
        memcpy(buf, fz_ini_data__ + fz_open_pos__[fd], take);
        fz_open_pos__[fd] += take;
        return (int)take;
    }
    return 0;
}
int vfs__close(int fd)
{
    if (fd >= 0 && fd < 8)
    {
        fz_open_kind__[fd] = 0;
        fz_open_pos__[fd] = 0;
    }
    return 0;
}
static int fz_users_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    (void)node;
    u32 len = (u32)(sizeof(fz_users_ini__) - 1);
    if (off >= len)
        return 0;
    u32 rem = len - (u32)off;
    u32 take = (sz < rem) ? sz : rem;
    memcpy(buf, fz_users_ini__ + off, take);
    return (int)take;
}
struct vfs_node *vfs__open_node_detached(const char *path, int flags)
{
    (void)flags;
    if (!path || vfs__strcasecmp(path, "/System/Configuration/users.ini") != 0)
        return NULL;
    struct vfs_node *n = (struct vfs_node *)malloc(sizeof(*n));
    if (!n)
        return NULL;
    memset(n, 0, sizeof(*n));
    n->read_ = fz_users_read;
    n->size_ = (u32)(sizeof(fz_users_ini__) - 1);
    return n;
}
struct vfs_node *vfs__open_node_abs(const char *abs_path, int flags)
{
    return vfs__open_node_detached(abs_path, flags);
}
int vfs__node_pread(struct vfs_node *node, u64 offset, u8 *buf, int count)
{
    if (!node || !node->read_ || !buf || count <= 0)
        return 0;
    return node->read_(node, offset, (u32)count, buf);
}
void vfs__rel_node(struct vfs_node *node)
{
    free(node);
}
int uaccess__from_user(void *out_kdst, const void *user_src, u64 len)
{
    if (!out_kdst || !user_src)
        return -err_fault;
    memcpy(out_kdst, user_src, (size_t)len);
    return 0;
}
int uaccess__to_user(void *user_dst, const void *kern_src, u64 len)
{
    if (!user_dst || !kern_src)
        return -err_fault;
    memcpy(user_dst, kern_src, (size_t)len);
    return 0;
}
isize uaccess__str_from_user(char *out_kdst, const char *user_src, u64 max_len)
{
    if (!out_kdst || !user_src || max_len == 0)
        return -err_fault;
    u64 i = 0;
    while (i + 1 < max_len && user_src[i])
    {
        out_kdst[i] = user_src[i];
        i++;
    }
    if (user_src[i] != '\0' && i + 1 >= max_len)
    {
        out_kdst[max_len - 1] = '\0';
        return (isize)(max_len - 1);
    }
    out_kdst[i] = '\0';
    return (isize)i;
}
int task__send_sig(struct task *t, int sig)
{
    fz_abort_sigs__++;
    if (t && sig >= 1 && sig < 32)
        t->pending_signals_ |= (1U << sig);
    return 0;
}
void sha256__init(struct sha256_ctx *ctx)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->state_[0] = 0x6a09e667U;
}
void sha256__update(struct sha256_ctx *ctx, const void *data, u32 len)
{
    const u8 *p = (const u8 *)data;
    for (u32 i = 0; i < len; i++)
        ctx->state_[i & 7] = ctx->state_[i & 7] * 16777619U ^ p[i];
}
void sha256__final(struct sha256_ctx *ctx, u8 out_digest[32])
{
    memcpy(out_digest, ctx->state_, 32);
}
static void read_cstr(const uint8_t **cur, const uint8_t *end, char *dst, size_t cap)
{
    if (*cur >= end || cap == 0)
    {
        if (cap)
            dst[0] = '\0';
        return;
    }
    size_t len = (size_t)(**cur);
    (*cur)++;
    if (len > (size_t)(end - *cur))
        len = (size_t)(end - *cur);
    size_t take = (len < cap - 1) ? len : (cap - 1);
    memcpy(dst, *cur, take);
    dst[take] = '\0';
    *cur += len;
}
static bool in_uid_set(int v, int a, int b, int c)
{
    return v == a || v == b || v == c;
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_perm", size);
    if (size < 12)
        return 0;
    const uint8_t *cur = data;
    const uint8_t *end = data + size;
    uint8_t mode_bits = *cur++;
    uint8_t uid_sel = *cur++;
    uint8_t stat_bits = *cur++;
    fz_ini_safe__ = (mode_bits & 1U) != 0;
    fz_drive_d__ = (mode_bits & 2U) != 0;
    fz_tmp_nosuid__ = (mode_bits & 4U) != 0;
    memset(&fz_dyn_stat__, 0, sizeof(fz_dyn_stat__));
    fz_dyn_stat__.uid_ = (stat_bits & 1U) ? 0U : 1000U;
    fz_dyn_stat__.gid_ = (stat_bits & 2U) ? 0U : 1000U;
    fz_dyn_stat__.mode_ = 0100755U | ((stat_bits & 4U) ? 04000U : 0U) | ((stat_bits & 8U) ? 020U : 0U);
    fz_dyn_stat__.st_dev_ = 1;
    fz_dyn_stat__.st_ino_ = 42;
    size_t ini_sz = (size_t)(*cur++);
    if (ini_sz > (size_t)(end - cur))
        ini_sz = (size_t)(end - cur);
    if (ini_sz >= sizeof(fz_ini_data__))
        ini_sz = sizeof(fz_ini_data__) - 1;
    memcpy(fz_ini_data__, cur, ini_sz);
    fz_ini_data__[ini_sz] = '\0';
    fz_ini_len__ = (u32)ini_sz;
    cur += ini_sz;
    memset(fz_open_kind__, 0, sizeof(fz_open_kind__));
    memset(fz_open_pos__, 0, sizeof(fz_open_pos__));
    posix__init_policy();
    static struct task t__;
    memset(&t__, 0, sizeof(t__));
    t__.is_ring3_ = true;
    t__.pid_ = 100;
    t__.ppid_ = 1;
    t__.uid_ = (uid_sel & 1U) ? 1000 : ((uid_sel & 2U) ? 1001 : 0);
    t__.euid_ = (uid_sel & 4U) ? 0 : t__.uid_;
    t__.suid_ = (uid_sel & 8U) ? 0 : t__.euid_;
    t__.gid_ = 1000;
    t__.egid_ = 1000;
    t__.sgid_ = 1000;
    t__.ngroups_ = 1;
    t__.groups_[0] = 100;
    strcpy(t__.cwd_, "/Users/Common");
    strcpy(t__.root_dir_, "/");
    cur_task = &t__;
    task_queue__ = &t__;
    t__.global_next_ = &t__;
    for (int step = 0; step < 24 && cur < end; step++)
    {
        uint8_t op = *cur++ % 7U;
        if (op == 0)
        {
            char prom[128];
            read_cstr(&cur, end, prom, sizeof(prom));
            u32 old_active = t__.is_pledge_active_;
            u32 old_flags = t__.pledge_flags_;
            u64 rc = sys_pledge_handler((u64)(uintptr_t)prom, 0, 0);
            if (rc == 0 && old_active)
                assert((t__.pledge_flags_ & ~old_flags) == 0);
            if (t__.is_pledge_active_)
            {
                assert(is_pledge_ok(&t__, SYS_EXIT) == ((t__.pledge_flags_ & PLEDGE_STDIO) != 0));
                if ((t__.pledge_flags_ & PLEDGE_CONFIG) == 0)
                    assert(!is_pledge_ok(&t__, SYS_SETUID));
                if ((t__.pledge_flags_ & PLEDGE_WPATH) == 0)
                    assert(!is_open_pledge_ok(&t__, O_WRONLY));
                if ((t__.pledge_flags_ & (PLEDGE_STDIO | PLEDGE_UNIX)) != 0)
                    assert(is_ioctl_pledge_ok(&t__, 0x5401U));
                else
                    assert(!is_ioctl_pledge_ok(&t__, 0x5401U));
                if ((t__.pledge_flags_ & PLEDGE_UNIX) == 0)
                    assert(!is_ioctl_pledge_ok(&t__, 0x9999U));
            }
        }
        else if (op == 1)
        {
            char pbuf[160];
            char perms[16];
            read_cstr(&cur, end, pbuf, sizeof(pbuf));
            read_cstr(&cur, end, perms, sizeof(perms));
            bool was_locked = t__.is_unveil_locked_;
            bool had_same_path = false;
            u32 prev_mask = 0;
            if (t__.is_unveil_active_ && t__.unveil_paths_)
            {
                char npath[256];
                vfs__norm_task_path(pbuf, t__.cwd_, npath, sizeof(npath));
                for (int ui = 0; ui < t__.unveil_count_; ui++)
                {
                    if (vfs__strcasecmp(t__.unveil_paths_[ui], npath) == 0)
                    {
                        had_same_path = true;
                        for (u32 b = 0; b < 4; b++)
                        {
                            if (is_unveil_safe_ok(&t__, npath, 1U << b))
                                prev_mask |= (1U << b);
                        }
                        break;
                    }
                }
            }
            int prev_cnt = t__.unveil_count_;
            u64 rc = sys_unveil_handler((u64)(uintptr_t)pbuf, (u64)(uintptr_t)perms, 0);
            if (was_locked)
            {
                assert(rc == (u64)-err_perm);
                assert(t__.unveil_count_ == prev_cnt);
            }
            else if (rc == 0 && had_same_path)
            {
                char npath[256];
                vfs__norm_task_path(pbuf, t__.cwd_, npath, sizeof(npath));
                for (u32 b = 0; b < 4; b++)
                {
                    if (is_unveil_safe_ok(&t__, npath, 1U << b))
                        assert((prev_mask & (1U << b)) != 0);
                }
            }
            if ((pbuf[0] == '\0') && (perms[0] == '\0') && (step & 1))
                sys_unveil_handler(0, 0, 0);
        }
        else if (op == 2)
        {
            char probe[160];
            read_cstr(&cur, end, probe, sizeof(probe));
            u32 req = 1U << (step & 3);
            (void)is_unveil_ok(&t__, probe, req);
            char norm[256];
            vfs__norm_task_path(probe, t__.cwd_, norm, sizeof(norm));
            (void)is_unveil_safe_ok(&t__, norm, req);
            if (t__.is_unveil_active_ && t__.unveil_count_ == 1 &&
                vfs__strcasecmp(t__.unveil_paths_[0], "/Users/Common") == 0)
            {
                assert(!is_unveil_ok(&t__, "/Users/Common2", UNVEIL_READ));
                assert(!is_unveil_ok(&t__, "/Users/Common/../alice", UNVEIL_READ));
            }
        }
        else if (op == 3 && cur + 3 <= end)
        {
            int init_u = t__.uid_;
            int init_eu = t__.euid_;
            int init_su = t__.suid_;
            int r = (int)(int8_t)*cur++;
            int e = (int)(int8_t)*cur++;
            int s = (int)(int8_t)*cur++;
            sys_setresuid_handler((u64)(long long)r, (u64)(long long)e, (u64)(long long)s);
            if (init_eu != 0)
            {
                assert(in_uid_set(t__.uid_, init_u, init_eu, init_su));
                assert(in_uid_set(t__.euid_, init_u, init_eu, init_su));
                assert(in_uid_set(t__.suid_, init_u, init_eu, init_su));
            }
            if (t__.euid_ != 0)
                assert(sys_setgroups_handler(0, 0, 0) == (u64)-err_perm);
            u32 gbuf[16];
            sys_getgroups_handler(16, (u64)(uintptr_t)gbuf, 0);
        }
        else if (op == 4)
        {
            char path_in[160];
            char norm[256];
            read_cstr(&cur, end, path_in, sizeof(path_in));
            vfs__norm_task_path(path_in, t__.cwd_, norm, sizeof(norm));
            (void)vfs__check_dac_read(norm);
            (void)vfs__check_dac_write(norm);
            (void)vfs__access(path_in, (step & 7));
            if (t__.euid_ == 1000)
            {
                assert(vfs__check_dac_read("/System/Configuration/users.ini") == -err_acces);
                assert(vfs__check_dac_read("/Users/alice/secret") == -err_acces);
                assert(vfs__check_dac_write("/Users/alice/secret") == -err_acces);
                assert(vfs__check_dac_write("/dev/hda") == -err_acces);
                assert(vfs__check_dac_write("/tmp/services.status") == -err_acces);
            }
        }
        else if (op == 5)
        {
            static struct task child__;
            memset(&child__, 0, sizeof(child__));
            child__.is_ring3_ = true;
            child__.pid_ = 101;
            char ep[128];
            read_cstr(&cur, end, ep, sizeof(ep));
            elf__apply_setuid_and_posix_stat(&child__, &t__, ep[0] ? ep : fz_dyn_path__, &fz_dyn_stat__, true);
            if (t__.is_pledge_active_ || t__.is_unveil_active_ || (t__.root_dir_[0] == '/' && t__.root_dir_[1] != '\0'))
            {
                int oe = -1;
                int os = -1;
                bool sec = false;
                elf__check_setuid_stat(fz_dyn_path__, &fz_dyn_stat__, true, &t__, &oe, &os, &sec);
                assert(oe == t__.euid_);
            }
            if (!fz_ini_safe__ && child__.euid_ != 0 && !child__.is_posix_oz_)
                assert(child__.is_posix_allowed_ == 0);
            if (child__.unveil_paths_)
            {
                mfree_kern(child__.unveil_paths_);
                child__.unveil_paths_ = NULL;
            }
        }
        else
        {
            char kv[64];
            read_cstr(&cur, end, kv, sizeof(kv));
            (void)is_elf_unsafe_env(kv);
            char croot[128];
            read_cstr(&cur, end, croot, sizeof(croot));
            if (t__.euid_ != 0)
                assert(sys_chroot_handler((u64)(uintptr_t)croot, 0, 0) == (u64)-err_perm);
        }
    }
    if (t__.unveil_paths_)
    {
        mfree_kern(t__.unveil_paths_);
        t__.unveil_paths_ = NULL;
    }
    cur_task = NULL;
    task_queue__ = NULL;
    return 0;
}

// end