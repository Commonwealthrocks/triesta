// drivefs.c
// last updated: 24/11/2026
#include "drivefs.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "fs/vfs/vfs_internal.h"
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
static void drive__label_to_id(const char *label, char *out_id, int cap)
{
    int i = 0;
    while (label && label[i] && label[i] != ':' && i < cap - 1)
    {
        char c = label[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        out_id[i] = c;
        i++;
    }
    out_id[i] = '\0';
}
static int drivefs__mount(int drive, struct vfs_mount *mount)
{
    (void)drive;
    (void)mount;
    return 0;
}
static int drivefs__open_node(struct vfs_mount *mount, const char *path, int flags, struct vfs_node **out_node)
{
    (void)mount;
    (void)flags;
    (void)out_node;
    if (!path || path[0] == '\0' || (path[0] == '/' && path[1] == '\0'))
        return -err_isdir;
    const char *p = (path[0] == '/') ? (path + 1) : path;
    if (!*p || has_slash_ch(p))
        return -err_noent;
    if (vfs__find_mount_by_drive(p))
        return -err_isdir;
    return -err_noent;
}
static int drivefs__readdir(struct vfs_mount *mount, const char *path, struct vfs_dirent *entries, int max_entries)
{
    (void)mount;
    if (!entries || max_entries <= 0)
        return -err_inval;
    if (path && path[0] != '\0' && !(path[0] == '/' && path[1] == '\0'))
        return -err_noent;
    struct vfs_mount *mounts[64];
    int mcnt = vfs__fetch_mounts(mounts, 64);
    int count = 0;
    for (int i = 0; i < mcnt && count < max_entries; i++)
    {
        if (!mounts[i] || !mounts[i]->drive_label_[0])
            continue;
        drive__label_to_id(mounts[i]->drive_label_, entries[count].name_, sizeof(entries[count].name_));
        entries[count].size_ = 0;
        entries[count].is_dir_ = true;
        count++;
    }
    return count;
}
static int drivefs__stat(struct vfs_mount *mount, const char *path, struct stat *out_st)
{
    (void)mount;
    if (!out_st)
        return -err_inval;
    if (!path || path[0] == '\0' || (path[0] == '/' && path[1] == '\0'))
    {
        out_st->size_ = 0;
        out_st->is_dir_ = 1;
        out_st->mode_ = 0040555U;
        return 0;
    }
    const char *p = (path[0] == '/') ? (path + 1) : path;
    if (!*p || has_slash_ch(p))
        return -err_noent;
    if (vfs__find_mount_by_drive(p))
    {
        out_st->size_ = 0;
        out_st->is_dir_ = 1;
        out_st->mode_ = 0040555U;
        return 0;
    }
    return -err_noent;
}
struct vfs_fs_ops drive_fs_ops__ =
    {
        .name_ = "drivefs",
        .mount_ = drivefs__mount,
        .open_node_ = drivefs__open_node,
        .readdir_ = drivefs__readdir,
        .stat_ = drivefs__stat};

// end