// devpts.c
// last updated: 14/12/2026
#include "fs/devpts.h"
#include "posix/errno.h"
#include "core/task.h"
#include "dlib/string.h"
#include "drivers/pty.h"
#include "mm/heap.h"
void devpts__init(void)
{
    // backed dynamically by pty driver
}
static int devpts__parse_id(const char *path)
{
    if (!path)
        return -err_inval;
    while (*path == '/')
        path++;
    if (*path < '0' || *path > '9')
        return -err_inval;
    int id = 0;
    while (*path >= '0' && *path <= '9')
    {
        id = id * 10 + (*path - '0');
        path++;
    }
    if (*path != '\0')
        return -err_inval;
    return id;
}
static int devpts__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    devpts__init();
    mount->fs_data_ = (void *)1;
    return 0;
}
static int devpts__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    (void)mount;
    (void)flags;
    if (!path || !out_node)
        return -err_inval;
    const char *p = path;
    while (*p == '/')
        p++;
    if (*p == '\0')
        return -err_isdir;
    int id = devpts__parse_id(path);
    if (id < 0 || !is_pty_active(id))
        return -err_noent;
    struct pty_pair *pty = pty__fetch_by_id(id);
    if (!pty)
        return -err_noent;
    if (!is_pty_slave_unlocked(id))
        return -err_io;
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->euid_ != 0 && pty->owner_uid_ != (u32)cur_task->euid_)
        return -err_acces;
    struct vfs_node *node = mk_pty_slave_node(id);
    if (!node)
        return -err_nomem;
    *out_node = node;
    return 0;
}
static int devpts__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    (void)mount;
    if (!entries || max_entries <= 0)
        return -err_inval;
    while (path && *path == '/')
        path++;
    if (path && *path != '\0')
    {
        int id = devpts__parse_id(path);
        return (id >= 0 && is_pty_active(id)) ? -err_notdir : -err_noent;
    }
    int count = 0;
    if (count < max_entries)
    {
        strcpy(entries[count].name_, ".");
        entries[count].is_dir_ = true;
        entries[count].size_ = 0;
        count++;
    }
    if (count < max_entries)
    {
        strcpy(entries[count].name_, "..");
        entries[count].is_dir_ = true;
        entries[count].size_ = 0;
        count++;
    }
    for (int id = 0; id < MAX_PTYS && count < max_entries; id++)
    {
        if (is_pty_active(id))
        {
            char num[16];
            int len = 0;
            int val = id;
            do
            {
                num[len++] = (char)('0' + (val % 10));
                val /= 10;
            } while (val > 0);
            for (int j = 0; j < len; j++)
                entries[count].name_[j] = num[len - 1 - j];
            entries[count].name_[len] = '\0';
            entries[count].is_dir_ = false;
            entries[count].size_ = 0;
            count++;
        }
    }
    return count;
}
static int devpts__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!out_st)
        return -err_inval;
    while (path && *path == '/')
        path++;
    if (!path || *path == '\0')
    {
        out_st->is_dir_ = 1;
        out_st->size_ = 0;
        out_st->mode_ = 0040755;
        out_st->uid_ = 0;
        out_st->gid_ = 0;
        out_st->mtime_ = 0;
        return 0;
    }
    int id = devpts__parse_id(path);
    if (id < 0 || !is_pty_active(id))
        return -err_noent;
    struct pty_pair *pty = pty__fetch_by_id(id);
    out_st->is_dir_ = 0;
    out_st->size_ = 0;
    out_st->mode_ = 0020620;
    out_st->uid_ = pty ? pty->owner_uid_ : 0;
    // tty group
    out_st->gid_ = 5;
    out_st->mtime_ = 0;
    return 0;
}
static int devpts__mkdir(struct vfs_mount *mount, const char *path)
{
    (void)mount;
    (void)path;
    return -err_acces;
}
static int devpts__unlink(struct vfs_mount *mount, const char *path)
{
    (void)mount;
    (void)path;
    return -err_acces;
}
static int devpts__rename(struct vfs_mount *mount, const char *old_path, const char *new_path)
{
    (void)mount;
    (void)old_path;
    (void)new_path;
    return -err_acces;
}
static int devpts__chmod(struct vfs_mount *mount, const char *path, u32 mode)
{
    (void)mount;
    (void)mode;
    int id = devpts__parse_id(path);
    if (id < 0 || !is_pty_active(id))
        return -err_noent;
    struct pty_pair *pty = pty__fetch_by_id(id);
    if (!pty)
        return -err_noent;
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->euid_ != 0 && cur_task->euid_ != (i32)pty->owner_uid_)
        return -err_perm;
    return 0;
}
static int devpts__chown(struct vfs_mount *mount, const char *path, u32 uid, u32 gid)
{
    (void)mount;
    (void)gid;
    int id = devpts__parse_id(path);
    if (id < 0 || !is_pty_active(id))
        return -err_noent;
    struct pty_pair *pty = pty__fetch_by_id(id);
    if (!pty)
        return -err_noent;
    if (cur_task && cur_task->is_ring3_ &&
        cur_task->euid_ != 0 && (cur_task->euid_ != (i32)pty->owner_uid_ || uid != (u32)cur_task->euid_))
        return -err_perm;
    pty->owner_uid_ = uid;
    return 0;
}
struct vfs_fs_ops devpts_fs_ops__ =
    {
        .name_ = "devpts",
        .mount_ = devpts__mount,
        .open_node_ = devpts__open_node,
        .readdir_ = devpts__readdir,
        .mkdir_ = devpts__mkdir,
        .unlink_ = devpts__unlink,
        .rename_ = devpts__rename,
        .stat_ = devpts__stat,
        .chmod_ = devpts__chmod,
        .chown_ = devpts__chown};

// end