// vfs_mount.c
// last updated: 19/11/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "fs/path_handler.h"
#include "fs/ext2.h"
#include "fs/fat32.h"
#include "drivers/blkdev.h"
#include "drivers/bcache.h"
#include "mm/heap.h"
#define MAX_MOUNTS 16
static struct vfs_mount mount_table__[MAX_MOUNTS];
static int num_mounts__ = 0;
void vfs__norm_task_path(const char *path, const char *cwd, char *out_path, int sz)
{
    path__norm_full(path, cwd, out_path, sz);
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
    {
        char joined[256];
        int rlen = strlen(cur_task->root_dir_);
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
        strncpy(out_path, joined, sz - 1);
        out_path[sz - 1] = '\0';
    }
}
int vfs__mount(const char *mount_point, int drive, struct vfs_fs_ops *ops)
{
    if (!mount_point || !ops || !ops->mount_)
        return -err_inval;
    if (vfs__fetch_mount_by_path(mount_point) != 0)
        return -err_busy;
    if (num_mounts__ >= MAX_MOUNTS)
        return -err_nospc;
    struct vfs_mount *m = &mount_table__[num_mounts__];
    strncpy(m->mount_point_, mount_point, 63);
    m->mount_point_[63] = '\0';
    m->drive_ = drive;
    m->ops_ = ops;
    m->fs_data_ = 0;
    m->flags_ = 0;
    int res = ops->mount_(drive, m);
    if (res != 0)
        return res;
    num_mounts__++;
    return 0;
}
int vfs__mount_blkdev(const char *dev_name, const char *mount_point, const char *fs_type)
{
    if (!dev_name || !dev_name[0] || !mount_point || !mount_point[0])
        return -err_inval;
    const char *raw_dev = dev_name;
    if (vfs__strncasecmp(raw_dev, "/dev/", 5) == 0)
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
    char safe_mp[256];
    vfs__norm_task_path(mount_point, vfs__fetch_cur_cwd(), safe_mp, (int)sizeof(safe_mp));
    usize mlen = strlen(safe_mp);
    if (mlen == 0 || mlen >= 63)
        return -err_nametoolong;
    if (strcmp(safe_mp, "/") == 0 || vfs__fetch_mount_by_path(safe_mp) != 0)
        return -err_busy;
    struct stat st;
    if (vfs__stat(safe_mp, &st) != 0)
        return -err_noent;
    if (!st.is_dir_)
        return -err_notdir;
    bool try_ext2 = (!fs_type || !fs_type[0] || vfs__strcasecmp(fs_type, "auto") == 0 || vfs__strcasecmp(fs_type, "ext2") == 0);
    bool try_fat32 = (!fs_type || !fs_type[0] || vfs__strcasecmp(fs_type, "auto") == 0 || vfs__strcasecmp(fs_type, "fat32") == 0);
    if (!try_ext2 && !try_fat32)
        return -err_inval;
    if (try_ext2 && vfs__mount(safe_mp, drive, &ext2_fs_ops__) == 0)
        return 0;
    if (try_fat32 && vfs__mount(safe_mp, drive, &fat32_fs_ops__) == 0)
        return 0;
    return -err_inval;
}
int vfs__unmount(const char *mount_point)
{
    if (!mount_point || !mount_point[0])
        return -err_inval;
    char safe_mp[256];
    vfs__norm_task_path(mount_point, vfs__fetch_cur_cwd(), safe_mp, (int)sizeof(safe_mp));
    if (strcmp(safe_mp, "/") == 0 ||
        vfs__strcasecmp(safe_mp, "/dev") == 0 ||
        vfs__strcasecmp(safe_mp, "/proc") == 0 ||
        vfs__strcasecmp(safe_mp, "/tmp") == 0 ||
        vfs__strcasecmp(safe_mp, "/temp") == 0 ||
        vfs__strcasecmp(safe_mp, "/dev/pts") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/Process") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/Drivers") == 0 ||
        vfs__strcasecmp(safe_mp, "/System/IPC") == 0)
        return -err_busy;
    int found = -1;
    for (int i = 0; i < num_mounts__; i++)
    {
        if (strcmp(mount_table__[i].mount_point_, safe_mp) == 0)
        {
            found = i;
            break;
        }
    }
    if (found < 0)
        return -err_noent;
    bcache__flush();
    if (mount_table__[found].ops_ == &ext2_fs_ops__ && mount_table__[found].fs_data_)
    {
        struct ext2_fs_info *fs = (struct ext2_fs_info *)mount_table__[found].fs_data_;
        if (fs->bgd_)
            mfree_kern(fs->bgd_);
        mfree_kern(fs);
    }
    for (int i = found; i + 1 < num_mounts__; i++)
        mount_table__[i] = mount_table__[i + 1];
    num_mounts__--;
    memset(&mount_table__[num_mounts__], 0, sizeof(struct vfs_mount));
    return 0;
}
int vfs__fetch_mounts(struct vfs_mount **out_mounts, int max_count)
{
    if (!out_mounts || max_count <= 0)
        return 0;
    int n = num_mounts__ < max_count ? num_mounts__ : max_count;
    for (int i = 0; i < n; i++)
        out_mounts[i] = &mount_table__[i];
    return n;
}
struct vfs_mount *vfs__fetch_root_mount(void)
{
    for (int i = 0; i < num_mounts__; i++)
    {
        if (strcmp(mount_table__[i].mount_point_, "/") == 0)
            return &mount_table__[i];
    }
    return 0;
}
struct vfs_mount *vfs__fetch_mount_by_path(const char *path)
{
    for (int i = 0; i < num_mounts__; i++)
    {
        if (strcmp(mount_table__[i].mount_point_, path) == 0)
            return &mount_table__[i];
    }
    return 0;
}
int vfs__strncasecmp(const char *s1, const char *s2, usize n)
{
    for (usize i = 0; i < n; i++)
    {
        char c1 = s1[i];
        char c2 = s2[i];
        if (c1 >= 'A' && c1 <= 'Z')
            c1 += 32;
        if (c2 >= 'A' && c2 <= 'Z')
            c2 += 32;
        if (c1 != c2 || c1 == '\0')
            return (u8)c1 - (u8)c2;
    }
    return 0;
}
int vfs__strcasecmp(const char *s1, const char *s2)
{
    while (*s1 && *s2)
    {
        char c1 = (*s1 >= 'A' && *s1 <= 'Z') ? (*s1 + 32) : *s1;
        char c2 = (*s2 >= 'A' && *s2 <= 'Z') ? (*s2 + 32) : *s2;
        if (c1 != c2)
            return (u8)c1 - (u8)c2;
        s1++;
        s2++;
    }
    return (u8)*s1 - (u8)*s2;
}
struct vfs_mount *vfs__resolve_mount(const char *path, const char **out_rel_path)
{
    if (num_mounts__ == 0)
        return 0;
    int best_idx = -1;
    usize best_len = 0;
    // 😧
    for (int i = 0; i < num_mounts__; i++)
    {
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
        return 0;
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
    return m;
}
bool is_vfs_path_valid(const char *path)
{
    if (!path)
        return false;
    int i = 0;
    if (((path[0] >= 'a' && path[0] <= 'z') || (path[0] >= 'A' && path[0] <= 'Z')) && path[1] == ':')
        i = 2;
    for (; path[i]; i++)
    {
        u8 c = (u8)path[i];
        if (c < 32 || c == '<' || c == '>' || c == '|' || c == '*' || c == '?' || c == '"' || c == ':')
            return false;
    }
    return true;
}
void vfs__reset_mounts(void)
{
    num_mounts__ = 0;
}

// end