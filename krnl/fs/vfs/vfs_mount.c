// vfs_mount.c
// last updated: 01/12/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "core/lock.h"
#include "dlib/string.h"
#include "fs/path_handler.h"
#include "fs/ext2.h"
#include "fs/fat32.h"
#include "drivers/blkdev.h"
#include "drivers/bcache.h"
#include "mm/heap.h"
#define MAX_MOUNTS 64
// bump up to 64 max mounts although i don't think the OS will
// ever be put under such conditions or strain...
static struct vfs_mount mount_table__[MAX_MOUNTS];
static u32 next_mount_id__ = 1;
static smp_spinlock_t vfs_mount_lock__ = SMP_SPINLOCK_INIT;
static bool has_slash_ch(const char *s)
{
    while (s && *s)
    {
        if (*s == '/')
            return true;
        s++;
    }
    return false;
}
static char to_lower_ch(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}
static char to_upper_ch(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}
static bool is_label_match(const char *a, const char *b)
{
    if (!a || !b || !a[0] || !b[0])
        return false;
    int i = 0;
    while (a[i] && b[i])
    {
        if (to_lower_ch(a[i]) != to_lower_ch(b[i]))
            return false;
        i++;
    }
    return a[i] == b[i];
}
// normalize "d", "d:", "_2a", "_2a:" -> "D:", "_2A:"
static bool canon_drive_spec(const char *in, char *out_label, int label_cap, char *out_id, int id_cap)
{
    if (!in || !in[0])
        return false;
    char tmp[16];
    int n = 0;
    while (in[n] && in[n] != '/' && in[n] != '\\' && n < 13)
    {
        tmp[n] = in[n];
        n++;
    }
    if (in[n] != '\0')
        return false;
    if (n > 0 && tmp[n - 1] != ':')
    {
        tmp[n++] = ':';
    }
    tmp[n] = '\0';
    int pfx_len = 0;
    if (!path__parse_drive_prefix(tmp, &pfx_len, out_label, label_cap, out_id, id_cap))
        return false;
    return pfx_len == n;
}
// locked vfs_mount_lock__ ->
static bool is_drive_label_used__(const char *label, const struct vfs_mount *skip)
{
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (!mount_table__[i].is_used_ || &mount_table__[i] == skip)
            continue;
        if (is_label_match(mount_table__[i].drive_label_, label))
            return true;
    }
    return false;
}
// locked vfs_mount_lock__ ->
static void fmt_tier_label(int tier, char letter, char *out, int cap)
{
    if (tier <= 1)
    {
        if (cap >= 3)
        {
            out[0] = to_upper_ch(letter);
            out[1] = ':';
            out[2] = '\0';
        }
        return;
    }
    char num[12];
    int ni = 0;
    int t = tier;
    while (t > 0 && ni < 10)
    {
        num[ni++] = (char)('0' + (t % 10));
        t /= 10;
    }
    int pos = 0;
    if (pos < cap - 1)
        out[pos++] = '_';
    while (ni > 0 && pos < cap - 3)
        out[pos++] = num[--ni];
    if (pos < cap - 2)
    {
        out[pos++] = to_upper_ch(letter);
        out[pos++] = ':';
    }
    out[pos] = '\0';
}
// locked vfs_mount_lock__ ->
static int alloc_next_drive_label__(char *out_label, int cap)
{
    for (char ch = 'D'; ch <= 'Z'; ch++)
    {
        fmt_tier_label(1, ch, out_label, cap);
        if (!is_drive_label_used__(out_label, 0))
            return 0;
    }
    for (char ch = 'A'; ch <= 'B'; ch++)
    {
        fmt_tier_label(1, ch, out_label, cap);
        if (!is_drive_label_used__(out_label, 0))
            return 0;
    }
    fmt_tier_label(1, 'C', out_label, cap);
    if (!is_drive_label_used__(out_label, 0))
        return 0;
    for (int tier = 2; tier < 100; tier++)
    {
        for (char ch = 'A'; ch <= 'Z'; ch++)
        {
            fmt_tier_label(tier, ch, out_label, cap);
            if (!is_drive_label_used__(out_label, 0))
                return 0;
        }
    }
    return -err_nospc;
}
void vfs__norm_task_path(const char *path, const char *cwd, char *out_path, int sz)
{
    path__norm_full(path, cwd, out_path, sz);
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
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
}
int vfs__mount(const char *mount_point, int drive, struct vfs_fs_ops *ops)
{
    if (!mount_point || !ops || !ops->mount_)
        return -err_inval;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    int free_idx = -1;
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (mount_table__[i].is_used_)
        {
            if (strcmp(mount_table__[i].mount_point_, mount_point) == 0)
            {
                spin_unlock_irqrestore(&vfs_mount_lock__, f);
                return -err_busy;
            }
        }
        else if (free_idx < 0)
        {
            free_idx = i;
        }
    }
    if (free_idx < 0)
    {
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        return -err_nospc;
    }
    struct vfs_mount tmp;
    memset(&tmp, 0, sizeof(tmp));
    strncpy(tmp.mount_point_, mount_point, sizeof(tmp.mount_point_) - 1);
    tmp.drive_ = drive;
    tmp.ops_ = ops;
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    int res = ops->mount_(drive, &tmp);
    if (res != 0)
        return res;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (mount_table__[i].is_used_ && strcmp(mount_table__[i].mount_point_, mount_point) == 0)
        {
            spin_unlock_irqrestore(&vfs_mount_lock__, f);
            if (ops->unmount_)
                ops->unmount_(&tmp);
            return -err_busy;
        }
    }
    if (mount_table__[free_idx].is_used_)
    {
        free_idx = -1;
        for (int i = 0; i < MAX_MOUNTS; i++)
        {
            if (!mount_table__[i].is_used_)
            {
                free_idx = i;
                break;
            }
        }
    }
    if (free_idx < 0)
    {
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        if (ops->unmount_)
            ops->unmount_(&tmp);
        return -err_nospc;
    }
    tmp.is_used_ = true;
    tmp.mount_id_ = next_mount_id__++;
    if (tmp.mount_id_ == 0)
        tmp.mount_id_ = next_mount_id__++;
    mount_table__[free_idx] = tmp;
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return 0;
}
int vfs__bind_drive(struct vfs_mount *m, const char *opt_label)
{
    if (!m || !m->is_used_)
        return -err_inval;
    char canon[12] = {0};
    if (opt_label && opt_label[0] && vfs__strcasecmp(opt_label, "auto") != 0)
    {
        if (!canon_drive_spec(opt_label, canon, (int)sizeof(canon), 0, 0))
            return -err_inval;
    }
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    if (!m->is_used_)
    {
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        return -err_noent;
    }
    if (canon[0])
    {
        if (is_drive_label_used__(canon, m))
        {
            spin_unlock_irqrestore(&vfs_mount_lock__, f);
            return -err_busy;
        }
    }
    else
    {
        int rc = alloc_next_drive_label__(canon, (int)sizeof(canon));
        if (rc != 0)
        {
            spin_unlock_irqrestore(&vfs_mount_lock__, f);
            return rc;
        }
    }
    strncpy(m->drive_label_, canon, sizeof(m->drive_label_) - 1);
    m->drive_label_[sizeof(m->drive_label_) - 1] = '\0';
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return 0;
}
void vfs__unbind_drive(struct vfs_mount *m)
{
    if (!m)
        return;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    m->drive_label_[0] = '\0';
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
}
int vfs__resolve_drive(const char *label, char *out_mp, int cap)
{
    if (!label || !label[0] || !out_mp || cap < 2)
        return -err_inval;
    char canon[12];
    if (!canon_drive_spec(label, canon, (int)sizeof(canon), 0, 0))
        return -err_inval;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (mount_table__[i].is_used_ && is_label_match(mount_table__[i].drive_label_, canon))
        {
            strncpy(out_mp, mount_table__[i].mount_point_, (usize)(cap - 1));
            out_mp[cap - 1] = '\0';
            spin_unlock_irqrestore(&vfs_mount_lock__, f);
            return 0;
        }
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return -err_noent;
}
int vfs__match_drive_for_path(const char *canon_path, char *out_label, int label_cap, const char **out_rel)
{
    if (!canon_path || !canon_path[0])
        return -err_inval;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    int best_idx = -1;
    usize best_len = 0;
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (!mount_table__[i].is_used_ || !mount_table__[i].drive_label_[0])
            continue;
        const char *mp = mount_table__[i].mount_point_;
        usize mplen = strlen(mp);
        if (mplen == 1 && mp[0] == '/')
        {
            if (best_idx < 0)
            {
                best_idx = i;
                best_len = 1;
            }
        }
        else if (vfs__strncasecmp(canon_path, mp, mplen) == 0 &&
                 (canon_path[mplen] == '/' || canon_path[mplen] == '\0'))
        {
            if (mplen > best_len)
            {
                best_idx = i;
                best_len = mplen;
            }
        }
    }
    if (best_idx < 0)
    {
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        return -err_noent;
    }
    if (out_label && label_cap > 0)
    {
        strncpy(out_label, mount_table__[best_idx].drive_label_, (usize)(label_cap - 1));
        out_label[label_cap - 1] = '\0';
    }
    if (out_rel)
    {
        if (best_len == 1 && mount_table__[best_idx].mount_point_[0] == '/')
            *out_rel = canon_path;
        else
        {
            const char *rel = canon_path + best_len;
            *out_rel = (*rel == '\0') ? "/" : rel;
        }
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return 0;
}
struct vfs_mount *vfs__find_mount_by_drive(const char *label_or_id)
{
    char canon[12];
    if (!canon_drive_spec(label_or_id, canon, (int)sizeof(canon), 0, 0))
        return 0;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    struct vfs_mount *res = 0;
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (mount_table__[i].is_used_ && is_label_match(mount_table__[i].drive_label_, canon))
        {
            res = &mount_table__[i];
            break;
        }
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return res;
}
bool is_vfs_mount_alive(const struct vfs_mount *m, u32 mount_id)
{
    if (!m)
        return false;
    return m->is_used_ && m->mount_id_ == mount_id;
}
int vfs__mount_blkdev(const char *dev_name, const char *mount_point, const char *fs_type)
{
    if (!dev_name || !dev_name[0] || !mount_point || !mount_point[0])
        return -err_inval;
    const char *raw_dev = dev_name;
    if (vfs__strncasecmp(raw_dev, "/System/Drivers/", 16) == 0)
        raw_dev += 16;
    else if (vfs__strncasecmp(raw_dev, "/dev/", 5) == 0)
        raw_dev += 5;
    int drive = -1;
    if (raw_dev[0] == '#' && raw_dev[1] >= '0' && raw_dev[1] <= '9')
    {
        int n = 0;
        for (int i = 1; raw_dev[i] >= '0' && raw_dev[i] <= '9'; i++)
            n = n * 10 + (raw_dev[i] - '0');
        if (blk__fetch_dev(n))
            drive = n;
    }
    else
    {
        for (int i = 0; i < BLKDEV_MAX; i++)
        {
            const struct blk_dev *bd = blk__fetch_dev(i);
            if (bd && vfs__strcasecmp(bd->name_, raw_dev) == 0)
            {
                drive = i;
                break;
            }
        }
    }
    if (drive < 0)
        return -err_noent;
    char want_label[12] = {0};
    char want_id[12] = {0};
    bool bind_drive = false;
    char safe_mp[256];
    if (vfs__strcasecmp(mount_point, "auto") == 0)
    {
        irq_flags_t f;
        spin_lock_irqsave(&vfs_mount_lock__, &f);
        int rc = alloc_next_drive_label__(want_label, (int)sizeof(want_label));
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        if (rc != 0)
            return rc;
        canon_drive_spec(want_label, want_label, (int)sizeof(want_label), want_id, (int)sizeof(want_id));
        bind_drive = true;
        int pos = 0;
        const char *pfx = "/System/Drives/";
        while (pfx[pos])
        {
            safe_mp[pos] = pfx[pos];
            pos++;
        }
        int j = 0;
        while (want_id[j] && pos < 250)
            safe_mp[pos++] = want_id[j++];
        safe_mp[pos] = '\0';
    }
    else if (canon_drive_spec(mount_point, want_label, (int)sizeof(want_label), want_id, (int)sizeof(want_id)))
    {
        if (vfs__find_mount_by_drive(want_label) != 0)
            return -err_busy;
        bind_drive = true;
        int pos = 0;
        const char *pfx = "/System/Drives/";
        while (pfx[pos])
        {
            safe_mp[pos] = pfx[pos];
            pos++;
        }
        int j = 0;
        while (want_id[j] && pos < 250)
            safe_mp[pos++] = want_id[j++];
        safe_mp[pos] = '\0';
    }
    else
    {
        vfs__norm_task_path(mount_point, vfs__fetch_cur_cwd(), safe_mp, (int)sizeof(safe_mp));
        if (vfs__strncasecmp(safe_mp, "/System/Drives/", 15) == 0 && safe_mp[15] != '\0' && !has_slash_ch(safe_mp + 15))
        {
            if (canon_drive_spec(safe_mp + 15, want_label, (int)sizeof(want_label), want_id, (int)sizeof(want_id)))
            {
                if (vfs__find_mount_by_drive(want_label) != 0)
                    return -err_busy;
                bind_drive = true;
            }
        }
    }
    usize mlen = strlen(safe_mp);
    if (mlen == 0 || mlen >= 63)
        return -err_nametoolong;
    if (strcmp(safe_mp, "/") == 0 || vfs__fetch_mount_by_path(safe_mp) != 0)
        return -err_busy;
    if (!bind_drive)
    {
        struct stat st;
        if (vfs__stat(safe_mp, &st) != 0)
            return -err_noent;
        if (!st.is_dir_)
            return -err_notdir;
    }
    bool try_ext2 = (!fs_type || !fs_type[0] || vfs__strcasecmp(fs_type, "auto") == 0 || vfs__strcasecmp(fs_type, "ext2") == 0);
    bool try_fat32 = (!fs_type || !fs_type[0] || vfs__strcasecmp(fs_type, "auto") == 0 || vfs__strcasecmp(fs_type, "fat32") == 0);
    if (!try_ext2 && !try_fat32)
        return -err_inval;
    int mres = -err_inval;
    if (try_ext2 && vfs__mount(safe_mp, drive, &ext2_fs_ops__) == 0)
        mres = 0;
    else if (try_fat32 && vfs__mount(safe_mp, drive, &fat32_fs_ops__) == 0)
        mres = 0;
    if (mres != 0)
        return mres;
    if (bind_drive)
    {
        struct vfs_mount *mounted = vfs__fetch_mount_by_path(safe_mp);
        if (mounted)
        {
            int brc = vfs__bind_drive(mounted, want_label);
            if (brc != 0)
            {
                vfs__unmount(safe_mp);
                return brc;
            }
        }
    }
    return 0;
}
int vfs__unmount(const char *mount_point)
{
    if (!mount_point || !mount_point[0])
        return -err_inval;
    char safe_mp[256];
    char drv_label[12];
    if (canon_drive_spec(mount_point, drv_label, (int)sizeof(drv_label), 0, 0))
    {
        if (vfs__resolve_drive(drv_label, safe_mp, (int)sizeof(safe_mp)) != 0)
            return -err_noent;
    }
    else
    {
        vfs__norm_task_path(mount_point, vfs__fetch_cur_cwd(), safe_mp, (int)sizeof(safe_mp));
    }
    if (strcmp(safe_mp, "/") == 0 ||
        vfs__strcasecmp(safe_mp, "/dev") == 0 ||
        vfs__strcasecmp(safe_mp, "/proc") == 0 ||
        vfs__strcasecmp(safe_mp, "/tmp") == 0 ||
        vfs__strcasecmp(safe_mp, "/temp") == 0 ||
        vfs__strcasecmp(safe_mp, "/dev/pts") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/Process") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/Drivers") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/Drivers/pts") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/Hardware") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/Drives") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/IPC") == 0)
        return -err_busy;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    int found = -1;
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (mount_table__[i].is_used_ && vfs__strcasecmp(mount_table__[i].mount_point_, safe_mp) == 0)
        {
            found = i;
            break;
        }
    }
    if (found < 0)
    {
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        return -err_noent;
    }
    if (mount_table__[found].active_refs_ > 0)
    {
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        return -err_busy;
    }
    struct vfs_mount copy = mount_table__[found];
    memset(&mount_table__[found], 0, sizeof(struct vfs_mount));
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    bcache__flush();
    if (copy.ops_ && copy.ops_->unmount_)
        copy.ops_->unmount_(&copy);
    return 0;
}
bool vfs__mount_try_ref(struct vfs_mount *m)
{
    if (!m)
        return false;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    bool ok = (m >= &mount_table__[0] && m < &mount_table__[MAX_MOUNTS] && m->is_used_);
    if (ok)
        m->active_refs_++;
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return ok;
}
void vfs__mount_dec_ref(struct vfs_mount *m)
{
    if (!m)
        return;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    if (m >= &mount_table__[0] && m < &mount_table__[MAX_MOUNTS] && m->active_refs_ > 0)
        m->active_refs_--;
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
}
int vfs__fetch_mounts(struct vfs_mount **out_mounts, int max_count)
{
    if (!out_mounts || max_count <= 0)
        return 0;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    int n = 0;
    for (int i = 0; i < MAX_MOUNTS && n < max_count; i++)
    {
        if (mount_table__[i].is_used_)
            out_mounts[n++] = &mount_table__[i];
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return n;
}
struct vfs_mount *vfs__fetch_root_mount(void)
{
    return vfs__fetch_mount_by_path("/");
}
struct vfs_mount *vfs__fetch_mount_by_path(const char *path)
{
    if (!path)
        return 0;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    struct vfs_mount *res = 0;
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (mount_table__[i].is_used_ && vfs__strcasecmp(mount_table__[i].mount_point_, path) == 0)
        {
            res = &mount_table__[i];
            break;
        }
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return res;
}
int vfs__strncasecmp(const char *s1, const char *s2, usize n)
{
    for (usize i = 0; i < n; i++)
    {
        char c1 = to_lower_ch(s1[i]);
        char c2 = to_lower_ch(s2[i]);
        if (c1 != c2 || c1 == '\0')
            return (u8)c1 - (u8)c2;
    }
    return 0;
}
int vfs__strcasecmp(const char *s1, const char *s2)
{
    while (*s1 && *s2)
    {
        char c1 = to_lower_ch(*s1);
        char c2 = to_lower_ch(*s2);
        if (c1 != c2)
            return (u8)c1 - (u8)c2;
        s1++;
        s2++;
    }
    return (u8)to_lower_ch(*s1) - (u8)to_lower_ch(*s2);
}
struct vfs_mount *vfs__resolve_mount(const char *path, const char **out_rel_path)
{
    if (!path)
        return 0;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    int best_idx = -1;
    usize best_len = 0;
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (!mount_table__[i].is_used_)
            continue;
        const char *mp = mount_table__[i].mount_point_;
        usize mplen = strlen(mp);
        if (mplen == 1 && mp[0] == '/')
        {
            if (best_idx == -1)
            {
                best_idx = i;
                best_len = 1;
            }
        }
        else if (vfs__strncasecmp(path, mp, mplen) == 0 && (path[mplen] == '/' || path[mplen] == '\0'))
        {
            if (mplen > best_len)
            {
                best_idx = i;
                best_len = mplen;
            }
        }
    }
    if (best_idx == -1)
    {
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        return 0;
    }
    struct vfs_mount *m = &mount_table__[best_idx];
    if (out_rel_path)
    {
        if (best_len == 1 && m->mount_point_[0] == '/')
        {
            *out_rel_path = path;
        }
        else
        {
            const char *rel = path + best_len;
            if (*rel == '\0')
                rel = "/";
            *out_rel_path = rel;
        }
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return m;
}
bool is_vfs_path_valid(const char *path)
{
    if (!path)
        return false;
    int i = 0;
    if (!path__parse_drive_prefix(path, &i, 0, 0, 0, 0) &&
        (path[0] == '/' || path[0] == '\\'))
    {
        int skip = 0;
        while (path[skip] == '/' || path[skip] == '\\')
            skip++;
        int sub = 0;
        if (path__parse_drive_prefix(path + skip, &sub, 0, 0, 0, 0) &&
            (path[skip + sub] == '\0' || path[skip + sub] == '/' || path[skip + sub] == '\\'))
            i = skip + sub;
    }
    bool allow_hw_colon = (vfs__strncasecmp(path, "/System/Hardware/", 17) == 0);
    for (; path[i]; i++)
    {
        u8 c = (u8)path[i];
        if (c < 32 || c == '<' || c == '>' || c == '|' || c == '*' || c == '?' || c == '"' || (c == ':' && !allow_hw_colon))
            return false;
    }
    return true;
}
void vfs__reset_mounts(void)
{
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    memset(mount_table__, 0, sizeof(mount_table__));
    next_mount_id__ = 1;
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
}

// end