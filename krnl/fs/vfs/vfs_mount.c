// vfs_mount.c
// last updated: 26/12/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "core/lock.h"
#include "core/task.h"
#include "dlib/string.h"
#include "fs/path_handler.h"
#include "fs/ext2.h"
#include "fs/ext4.h"
#include "fs/fat32.h"
#include "drivers/blkdev.h"
#include "drivers/bcache.h"
#include "exec/elf.h"
#include "mm/heap.h"
extern struct task *task_queue__;
extern smp_spinlock_t global_task_lock__;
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
int vfs__norm_task_path(const char *path, const char *cwd, char *out_path, int sz)
{
    int nrc = path__norm_full(path, cwd, out_path, sz);
    if (nrc < 0)
        return nrc;
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
    {
        char *joined = vfs__path_alloc();
        if (!joined)
        {
            out_path[0] = '\0';
            return -err_nomem;
        }
        int rlen = (int)strlen(cur_task->root_dir_);
        while (rlen > 1 && cur_task->root_dir_[rlen - 1] == '/')
            rlen--;
        int max_out = (sz < VFS_PATH_MAX) ? sz : VFS_PATH_MAX;
        if (rlen >= max_out)
        {
            vfs__path_free(joined);
            out_path[0] = '\0';
            return -err_nametoolong;
        }
        int i = 0;
        for (; i < rlen; i++)
            joined[i] = cur_task->root_dir_[i];
        if (out_path[0] == '/' && out_path[1] == '\0')
        {
            joined[i] = '\0';
        }
        else
        {
            if (out_path[0] != '/')
            {
                if (i >= max_out - 1)
                {
                    vfs__path_free(joined);
                    out_path[0] = '\0';
                    return -err_nametoolong;
                }
                joined[i++] = '/';
            }
            int j = 0;
            while (out_path[j])
            {
                if (i >= max_out - 1)
                {
                    vfs__path_free(joined);
                    out_path[0] = '\0';
                    return -err_nametoolong;
                }
                joined[i++] = out_path[j++];
            }
            joined[i] = '\0';
        }
        strncpy(out_path, joined, (usize)(sz - 1));
        out_path[sz - 1] = '\0';
        vfs__path_free(joined);
    }
    return 0;
}
static bool is_blk_fs_ops(const struct vfs_fs_ops *ops)
{
    return ops && ops->name_ && (strcmp(ops->name_, "ext2") == 0 || strcmp(ops->name_, "ext4") == 0 || strcmp(ops->name_, "fat32") == 0);
}
static bool is_path_under_prefix(const char *path, const char *prefix)
{
    if (!path || !prefix || !prefix[0])
        return false;
    usize plen = strlen(prefix);
    if (plen == 1 && prefix[0] == '/')
        return path[0] == '/';
    return vfs__strncasecmp(path, prefix, plen) == 0 && (path[plen] == '\0' || path[plen] == '/');
}
static bool is_path_strictly_under(const char *path, const char *prefix)
{
    if (!path || !prefix || !prefix[0])
        return false;
    usize plen = strlen(prefix);
    if (plen == 1 && prefix[0] == '/')
        return path[0] == '/' && path[1] != '\0';
    return vfs__strncasecmp(path, prefix, plen) == 0 && path[plen] == '/' && path[plen + 1] != '\0';
}
static bool is_mount_busy_by_tasks(const char *safe_mp)
{
    irq_flags_t tf;
    spin_lock_irqsave(&global_task_lock__, &tf);
    bool is_busy = false;
    if (task_queue__)
    {
        struct task *curr = task_queue__;
        do
        {
            if (curr->state_ != _task_dead && curr->is_ring3_)
            {
                if (is_path_under_prefix(curr->cwd_, safe_mp) ||
                    (curr->root_dir_[0] == '/' && curr->root_dir_[1] != '\0' &&
                     is_path_under_prefix(curr->root_dir_, safe_mp)))
                {
                    is_busy = true;
                    break;
                }
            }
            curr = curr->global_next_;
        } while (curr != task_queue__);
    }
    spin_unlock_irqrestore(&global_task_lock__, tf);
    return is_busy;
}
bool has_vfs_nested_mount(const char *safe_path)
{
    if (!safe_path || !safe_path[0])
        return false;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    bool has_child = false;
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (mount_table__[i].is_used_ && is_path_strictly_under(mount_table__[i].mount_point_, safe_path))
        {
            has_child = true;
            break;
        }
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return has_child;
}
int vfs__mount(const char *mount_point, int drive, struct vfs_fs_ops *ops)
{
    if (!mount_point || !ops || !ops->mount_)
        return -err_inval;
    bool is_blk = is_blk_fs_ops(ops);
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    int free_idx = -1;
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (mount_table__[i].is_used_)
        {
            if (vfs__strcasecmp(mount_table__[i].mount_point_, mount_point) == 0)
            {
                spin_unlock_irqrestore(&vfs_mount_lock__, f);
                return -err_busy;
            }
            if (is_blk && is_blk_fs_ops(mount_table__[i].ops_) &&
                is_blk_overlapping(mount_table__[i].drive_, drive))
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
        if (mount_table__[i].is_used_ &&
            (vfs__strcasecmp(mount_table__[i].mount_point_, mount_point) == 0 ||
             (is_blk && is_blk_fs_ops(mount_table__[i].ops_) &&
              is_blk_overlapping(mount_table__[i].drive_, drive))))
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
static int resolve_blk_drive_name(const char *dev_name)
{
    if (!dev_name || !dev_name[0])
        return -1;
    const char *raw_dev = dev_name;
    if (vfs__strncasecmp(raw_dev, "/System/Drivers/", 16) == 0)
        raw_dev += 16;
    else if (vfs__strncasecmp(raw_dev, "/dev/", 5) == 0)
        raw_dev += 5;
    if (raw_dev[0] == '#' && raw_dev[1] >= '0' && raw_dev[1] <= '9')
    {
        int n = 0;
        for (int i = 1; raw_dev[i] >= '0' && raw_dev[i] <= '9'; i++)
            n = n * 10 + (raw_dev[i] - '0');
        return blk__fetch_dev(n) ? n : -1;
    }
    for (int i = 0; i < BLKDEV_MAX; i++)
    {
        const struct blk_dev *bd = blk__fetch_dev(i);
        if (bd && vfs__strcasecmp(bd->name_, raw_dev) == 0)
            return i;
    }
    return -1;
}
int vfs__mount_blkdev_ex(const char *dev_name, const char *mount_point, const char *fs_type, u32 mnt_flags)
{
    if (cur_task && cur_task->is_ring3_ &&
        (cur_task->is_unveil_active_ || (cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')))
        return -err_perm;
    if (!mount_point || !mount_point[0])
        return -err_inval;
    if (mnt_flags & MNT_REMOUNT)
    {
        char safe_mp[256];
        char drv_label[12];
        if (canon_drive_spec(mount_point, drv_label, (int)sizeof(drv_label), 0, 0))
        {
            if (vfs__resolve_drive(drv_label, safe_mp, (int)sizeof(safe_mp)) != 0)
                return -err_noent;
        }
        else
        {
            int nrc = vfs__norm_task_path(mount_point, vfs__fetch_cur_cwd(), safe_mp, (int)sizeof(safe_mp));
            if (nrc < 0)
                return nrc;
        }
        irq_flags_t rf;
        spin_lock_irqsave(&vfs_mount_lock__, &rf);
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
            spin_unlock_irqrestore(&vfs_mount_lock__, rf);
            return -err_noent;
        }
        u32 clean_flags = mnt_flags & (MNT_NOSUID | MNT_NODEV | MNT_RDONLY | MNT_NOEXEC);
        int rem_drive = mount_table__[found].drive_;
        bool is_blk_rem = is_blk_fs_ops(mount_table__[found].ops_);
        struct vfs_mount *rem_mnt = &mount_table__[found];
        bool has_sync_ref = false;
        mount_table__[found].flags_ = clean_flags;
        if (is_blk_rem && (clean_flags & MNT_RDONLY) && rem_mnt->ops_ && rem_mnt->ops_->sync_)
        {
            rem_mnt->active_refs_++;
            has_sync_ref = true;
        }
        spin_unlock_irqrestore(&vfs_mount_lock__, rf);
        if (has_sync_ref)
        {
            rem_mnt->ops_->sync_(rem_mnt);
            vfs__mount_dec_ref(rem_mnt);
        }
        if (is_blk_rem && (clean_flags & MNT_RDONLY))
        {
            bcache__flush_drive(rem_drive);
            blk__flush(rem_drive);
        }
        return 0;
    }
    if (!dev_name || !dev_name[0])
        return -err_inval;
    int drive = resolve_blk_drive_name(dev_name);
    if (drive < 0)
        return -err_noent;
    bool is_auto_mp = (vfs__strcasecmp(mount_point, "auto") == 0);
    int max_tries = is_auto_mp ? 4 : 1;
    for (int attempt = 0; attempt < max_tries; attempt++)
    {
        char want_label[12] = {0};
        char want_id[12] = {0};
        bool is_bind_drive = false;
        char safe_mp[256];
        if (is_auto_mp)
        {
            irq_flags_t f;
            spin_lock_irqsave(&vfs_mount_lock__, &f);
            int rc = alloc_next_drive_label__(want_label, (int)sizeof(want_label));
            spin_unlock_irqrestore(&vfs_mount_lock__, f);
            if (rc != 0)
                return rc;
            canon_drive_spec(want_label, want_label, (int)sizeof(want_label), want_id, (int)sizeof(want_id));
            is_bind_drive = true;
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
            is_bind_drive = true;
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
            int nrc = vfs__norm_task_path(mount_point, vfs__fetch_cur_cwd(), safe_mp, (int)sizeof(safe_mp));
            if (nrc < 0)
                return nrc;
            if (vfs__strncasecmp(safe_mp, "/System/Drives/", 15) == 0 && safe_mp[15] != '\0' && !has_slash_ch(safe_mp + 15))
            {
                if (canon_drive_spec(safe_mp + 15, want_label, (int)sizeof(want_label), want_id, (int)sizeof(want_id)))
                {
                    if (vfs__find_mount_by_drive(want_label) != 0)
                        return -err_busy;
                    is_bind_drive = true;
                }
            }
        }
        usize mlen = strlen(safe_mp);
        if (mlen == 0 || mlen >= (usize)(VFS_MOUNT_PATH_MAX - 1))
            return -err_nametoolong;
        if (strcmp(safe_mp, "/") == 0 || vfs__fetch_mount_by_path(safe_mp) != 0)
        {
            if (is_auto_mp && attempt + 1 < max_tries)
                continue;
            return -err_busy;
        }
        if (!is_bind_drive)
        {
            struct stat st;
            if (vfs__stat_abs(safe_mp, &st) != 0)
                return -err_noent;
            if (!st.is_dir_)
                return -err_notdir;
        }
        bool is_try_ext4 = (!fs_type || !fs_type[0] || vfs__strcasecmp(fs_type, "auto") == 0 || vfs__strcasecmp(fs_type, "ext4") == 0);
        bool is_try_ext2 = (!fs_type || !fs_type[0] || vfs__strcasecmp(fs_type, "auto") == 0 || vfs__strcasecmp(fs_type, "ext2") == 0);
        bool is_try_fat32 = (!fs_type || !fs_type[0] || vfs__strcasecmp(fs_type, "auto") == 0 || vfs__strcasecmp(fs_type, "fat32") == 0);
        if (!is_try_ext4 && !is_try_ext2 && !is_try_fat32)
            return -err_inval;
        int mres = -err_inval;
        if (is_try_ext4)
            mres = vfs__mount(safe_mp, drive, &ext4_fs_ops__);
        if (mres != 0 && mres != -err_busy && is_try_ext2)
            mres = vfs__mount(safe_mp, drive, &ext2_fs_ops__);
        if (mres != 0 && mres != -err_busy && is_try_fat32)
            mres = vfs__mount(safe_mp, drive, &fat32_fs_ops__);
        if (mres != 0)
        {
            if (is_auto_mp && mres == -err_busy && vfs__fetch_mount_by_path(safe_mp) != 0 && attempt + 1 < max_tries)
                continue;
            return mres;
        }
        u32 clean_flags = mnt_flags & (MNT_NOSUID | MNT_NODEV | MNT_RDONLY | MNT_NOEXEC);
        irq_flags_t ff;
        spin_lock_irqsave(&vfs_mount_lock__, &ff);
        for (int i = 0; i < MAX_MOUNTS; i++)
        {
            if (mount_table__[i].is_used_ && vfs__strcasecmp(mount_table__[i].mount_point_, safe_mp) == 0)
            {
                mount_table__[i].flags_ |= clean_flags;
                break;
            }
        }
        spin_unlock_irqrestore(&vfs_mount_lock__, ff);
        if (is_bind_drive)
        {
            struct vfs_mount *mounted = vfs__fetch_mount_by_path(safe_mp);
            if (mounted)
            {
                int brc = vfs__bind_drive(mounted, want_label);
                if (brc != 0)
                {
                    vfs__unmount(safe_mp);
                    if (is_auto_mp && brc == -err_busy && attempt + 1 < max_tries)
                        continue;
                    return brc;
                }
            }
        }
        return 0;
    }
    return -err_busy;
}
int vfs__mount_blkdev(const char *dev_name, const char *mount_point, const char *fs_type)
{
    return vfs__mount_blkdev_ex(dev_name, mount_point, fs_type, 0);
}
int vfs__unmount(const char *mount_point)
{
    if (cur_task && cur_task->is_ring3_ &&
        (cur_task->is_unveil_active_ || (cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')))
        return -err_perm;
    if (!mount_point || !mount_point[0])
        return -err_inval;
    char safe_mp[256];
    char drv_label[12];
    int blk_drv = -1;
    if (vfs__strncasecmp(mount_point, "/dev/", 5) == 0 ||
        vfs__strncasecmp(mount_point, "/System/Drivers/", 16) == 0)
        blk_drv = resolve_blk_drive_name(mount_point);
    if (blk_drv >= 0)
    {
        irq_flags_t df;
        spin_lock_irqsave(&vfs_mount_lock__, &df);
        bool is_found_dev = false;
        for (int i = 0; i < MAX_MOUNTS; i++)
        {
            if (mount_table__[i].is_used_ && is_blk_fs_ops(mount_table__[i].ops_) && mount_table__[i].drive_ == blk_drv)
            {
                strncpy(safe_mp, mount_table__[i].mount_point_, sizeof(safe_mp) - 1);
                safe_mp[sizeof(safe_mp) - 1] = '\0';
                is_found_dev = true;
                break;
            }
        }
        spin_unlock_irqrestore(&vfs_mount_lock__, df);
        if (!is_found_dev)
            return -err_noent;
    }
    else if (canon_drive_spec(mount_point, drv_label, (int)sizeof(drv_label), 0, 0))
    {
        if (vfs__resolve_drive(drv_label, safe_mp, (int)sizeof(safe_mp)) != 0)
            return -err_noent;
    }
    else
    {
        int nrc = vfs__norm_task_path(mount_point, vfs__fetch_cur_cwd(), safe_mp, (int)sizeof(safe_mp));
        if (nrc < 0)
            return nrc;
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
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (i != found && mount_table__[i].is_used_ &&
            is_path_strictly_under(mount_table__[i].mount_point_, mount_table__[found].mount_point_))
        {
            spin_unlock_irqrestore(&vfs_mount_lock__, f);
            return -err_busy;
        }
    }
    if (is_mount_busy_by_tasks(mount_table__[found].mount_point_))
    {
        spin_unlock_irqrestore(&vfs_mount_lock__, f);
        return -err_busy;
    }
    struct vfs_mount copy = mount_table__[found];
    memset(&mount_table__[found], 0, sizeof(struct vfs_mount));
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    u32 unm_dev = copy.mount_id_ ? copy.mount_id_ : 1U;
    elf__exec_cache_inval_dev(unm_dev);
    elf__dyn_cache_inval_dev(unm_dev);
    posix__hash_cache_inval_dev(unm_dev);
    if (is_blk_fs_ops(copy.ops_))
        bcache__flush_drive(copy.drive_);
    else
        bcache__flush();
    if (copy.ops_ && copy.ops_->unmount_)
        copy.ops_->unmount_(&copy);
    if (is_blk_fs_ops(copy.ops_))
    {
        bcache__invalidate_drive(copy.drive_);
        blk__flush(copy.drive_);
    }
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
int vfs__fetch_mounts_ref(struct vfs_mount **out_mounts, int max_count)
{
    if (!out_mounts || max_count <= 0)
        return 0;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    int n = 0;
    for (int i = 0; i < MAX_MOUNTS && n < max_count; i++)
    {
        if (mount_table__[i].is_used_)
        {
            mount_table__[i].active_refs_++;
            out_mounts[n++] = &mount_table__[i];
        }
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
static struct vfs_mount *resolve_mount_impl(const char *path, const char **out_rel_path, bool is_take_ref)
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
    if (is_take_ref)
        m->active_refs_++;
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
struct vfs_mount *vfs__resolve_mount(const char *path, const char **out_rel_path)
{
    return resolve_mount_impl(path, out_rel_path, false);
}
struct vfs_mount *vfs__resolve_mount_ref(const char *path, const char **out_rel_path)
{
    return resolve_mount_impl(path, out_rel_path, true);
}
bool is_vfs_path_noexec(const char *safe_path)
{
    if (!safe_path)
        return false;
    const char *rel = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel);
    if (!m)
        return false;
    bool is_nx = (m->flags_ & MNT_NOEXEC) != 0;
    vfs__mount_dec_ref(m);
    return is_nx;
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
bool is_vfs_blk_mounted(int drive)
{
    if (drive < 0)
        return false;
    bool is_hit = false;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (!mount_table__[i].is_used_ || mount_table__[i].drive_ < 0)
            continue;
        if (is_blk_overlapping(mount_table__[i].drive_, drive))
        {
            is_hit = true;
            break;
        }
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    return is_hit;
}
void vfs__sync_fs_mounts(void)
{
    struct vfs_mount *snap[MAX_MOUNTS];
    int n = 0;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (!mount_table__[i].is_used_ || !mount_table__[i].ops_ || !mount_table__[i].ops_->sync_)
            continue;
        if (n < MAX_MOUNTS)
        {
            mount_table__[i].active_refs_++;
            snap[n++] = &mount_table__[i];
        }
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    for (int i = 0; i < n; i++)
    {
        snap[i]->ops_->sync_(snap[i]);
        vfs__mount_dec_ref(snap[i]);
    }
}
void vfs__flush_block_mounts(void)
{
    int drives[MAX_MOUNTS];
    int n = 0;
    irq_flags_t f;
    spin_lock_irqsave(&vfs_mount_lock__, &f);
    for (int i = 0; i < MAX_MOUNTS; i++)
    {
        if (!mount_table__[i].is_used_ || mount_table__[i].drive_ < 0)
            continue;
        int d = mount_table__[i].drive_;
        bool is_dup = false;
        for (int k = 0; k < n; k++)
        {
            if (drives[k] == d)
            {
                is_dup = true;
                break;
            }
        }
        if (!is_dup && n < MAX_MOUNTS)
            drives[n++] = d;
    }
    spin_unlock_irqrestore(&vfs_mount_lock__, f);
    for (int i = 0; i < n; i++)
        blk__flush(drives[i]);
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