// vfs_ops.c
// last updated: 24/11/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "fs/path_handler.h"
#include "mm/heap.h"
#include "exec/elf.h"
static char cur_cwd__[256] = "/Users/Common";
char *vfs__fetch_cur_cwd(void)
{
    if (cur_task && cur_task->cwd_[0] != '\0')
        return cur_task->cwd_;
    return cur_cwd__;
}
int vfs__open(const char *path, int flags)
{
    if (!path)
        return -err_inval;
    if ((flags & 3) == 3)
        return -err_inval;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    if (!is_vfs_path_valid(safe_path))
        return -err_inval;
    if (vfs__check_dac_read(safe_path) != 0)
        return -err_acces;
    if (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND))
    {
        if (vfs__check_dac_write(safe_path) != 0)
            return -err_acces;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->open_node_)
        return -err_nosys;
    struct vfs_node *node = 0;
    int res = m->ops_->open_node_(m, rel_path, flags, &node);
    if (res < 0 || !node)
        return (res < 0) ? res : -err_noent;
    if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND))
        elf__exec_cache_inval_path(safe_path);
    node->refcount_ = 1;
    node->flags_ = (u32)flags;
    strncpy(node->vfs_path_, safe_path, sizeof(node->vfs_path_) - 1);
    node->vfs_path_[sizeof(node->vfs_path_) - 1] = '\0';
    if (node->dev_ == 0)
        node->dev_ = (u32)(m->drive_ + 1);
    if (flags & O_APPEND)
        node->position_ = node->size_;
    int fd = vfs__install_fd(node, (flags & O_CLOEXEC) ? FD_CLOEXEC : 0);
    if (fd < 0)
    {
        if (node->close_)
            node->close_(node);
        mfree_kern(node);
        return fd;
    }
    return fd;
}
int vfs__create(const char *path)
{
    int fd = vfs__open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd >= 0)
    {
        vfs__close(fd);
        return 0;
    }
    return fd;
}
int vfs__read(int fd, u8 *buf, int count)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if ((node->flags_ & 3) == O_WRONLY)
    {
        vfs__rel_node(node);
        return -err_badf;
    }
    if ((node->mode_ & 0xF000) == 0040000)
    {
        vfs__rel_node(node);
        return -err_isdir;
    }
    if (!node->read_)
    {
        vfs__rel_node(node);
        return -err_inval;
    }
    int read_bytes = node->read_(node, node->position_, (u32)count, buf);
    if (read_bytes > 0 && !node->is_socket_ && !node->is_pty_)
        node->position_ += (u32)read_bytes;
    vfs__rel_node(node);
    return read_bytes;
}
int vfs__write(int fd, const u8 *buf, int count)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if ((node->flags_ & (O_WRONLY | O_RDWR)) == 0)
    {
        vfs__rel_node(node);
        return -err_badf;
    }
    if (!node->write_)
    {
        vfs__rel_node(node);
        return -err_inval;
    }
    if (node->flags_ & O_APPEND)
        node->position_ = node->size_;
    int written_bytes = node->write_(node, node->position_, (u32)count, buf);
    if (written_bytes > 0 && !node->is_socket_ && !node->is_pty_)
    {
        node->position_ += (u32)written_bytes;
        if (node->position_ > node->size_)
            node->size_ = node->position_;
    }
    vfs__rel_node(node);
    return written_bytes;
}
i64 vfs__seek2(int fd, i64 off, int whence)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if (node->is_pty_ || node->is_socket_ || (node->mode_ & 0170000) == 0010000)
    {
        vfs__rel_node(node);
        return -err_spipe;
    }
    i64 base = 0;
    if (whence == SEEK_SET)
        base = 0;
    else if (whence == SEEK_CUR)
        base = (i64)node->position_;
    else if (whence == SEEK_END)
        base = (i64)node->size_;
    else
    {
        vfs__rel_node(node);
        return -err_inval;
    }
    i64 target = base + off;
    if (target < 0 || target > 0x7FFFFFFFLL)
    {
        vfs__rel_node(node);
        return -err_inval;
    }
    node->position_ = (u32)target;
    vfs__rel_node(node);
    return target;
}
int vfs__seek(int fd, int off)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if (off < 0)
        off = 0;
    if (off > (int)node->size_)
        off = (int)node->size_;
    node->position_ = (u32)off;
    vfs__rel_node(node);
    return off;
}
int vfs__ftruncate(int fd, u64 length)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if ((node->flags_ & (O_WRONLY | O_RDWR)) == 0)
    {
        vfs__rel_node(node);
        return -err_badf;
    }
    if (length > 0x7FFFFFFFULL || !node->truncate_)
    {
        vfs__rel_node(node);
        return -err_inval;
    }
    int res = node->truncate_(node, (u32)length);
    vfs__rel_node(node);
    return res;
}
int vfs__readdir(const char *path, struct vfs_dirent *out_entries, int max_entries)
{
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    if (vfs__check_dac_read(safe_path) != 0)
        return -err_acces;
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->readdir_)
        return -err_nosys;
    return m->ops_->readdir_(m, rel_path, out_entries, max_entries);
}
int vfs__chdir(const char *path)
{
    char *cwd = vfs__fetch_cur_cwd();
    char virt_path[256];
    char safe_path[256];
    path__norm_full(path, cwd, virt_path, 256);
    vfs__norm_task_path(path, cwd, safe_path, 256);
    if (virt_path[0] == '/' && virt_path[1] == '\0')
    {
        cwd[0] = '/';
        cwd[1] = '\0';
        return 0;
    }
    struct stat st;
    int sres = vfs__stat(virt_path, &st);
    if (sres != 0)
        return sres;
    if (!st.is_dir_)
        return -err_notdir;
    int i = 0;
    while (virt_path[i] && i < 255)
    {
        cwd[i] = virt_path[i];
        i++;
    }
    cwd[i] = '\0';
    (void)safe_path;
    return 0;
}
const char *vfs__getcwd(void)
{
    return vfs__fetch_cur_cwd();
}
void vfs__getcwd_win(char *out_buf, int buf_sz)
{
    if (!out_buf || buf_sz < 4)
        return;
    const char *cwd = vfs__fetch_cur_cwd();
    char label[12] = "C:";
    const char *rel = cwd;
    if (vfs__match_drive_for_path(cwd, label, (int)sizeof(label), &rel) != 0)
    {
        label[0] = 'C';
        label[1] = ':';
        label[2] = '\0';
        rel = cwd;
    }
    int out_idx = 0;
    for (int i = 0; label[i] && out_idx < buf_sz - 2; i++)
        out_buf[out_idx++] = label[i];
    if (!rel || (rel[0] == '/' && rel[1] == '\0') || rel[0] == '\0')
    {
        if (out_idx < buf_sz - 1)
            out_buf[out_idx++] = '\\';
    }
    else
    {
        int in_idx = 0;
        if (rel[0] != '/' && out_idx < buf_sz - 1)
            out_buf[out_idx++] = '\\';
        while (rel[in_idx] && out_idx < buf_sz - 1)
        {
            out_buf[out_idx++] = (rel[in_idx] == '/') ? '\\' : rel[in_idx];
            in_idx++;
        }
    }
    out_buf[out_idx] = '\0';
}
int vfs__mkdir_mode(const char *path, u32 mode)
{
    if (!is_vfs_path_valid(path))
        return -err_inval;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || (!m->ops_->mkdir_ && !m->ops_->mkdir_mode_))
        return -err_rofs;
    if (vfs__check_dac_write(safe_path) != 0)
        return -err_acces;
    if (m->ops_->mkdir_mode_)
        return m->ops_->mkdir_mode_(m, rel_path, mode);
    return m->ops_->mkdir_(m, rel_path);
}
int vfs__mkdir(const char *path)
{
    return vfs__mkdir_mode(path, 0777U);
}
int vfs__rmdir(const char *path)
{
    if (!path)
        return -err_inval;
    struct stat st;
    int sres = vfs__stat(path, &st);
    if (sres != 0)
        return sres;
    if (!st.is_dir_)
        return -err_notdir;
    return vfs__unlink(path);
}
int vfs__unlink(const char *path)
{
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->unlink_)
        return -err_rofs;
    if (vfs__check_dac_write(safe_path) != 0)
        return -err_acces;
    int res = m->ops_->unlink_(m, rel_path);
    if (res == 0)
        elf__exec_cache_inval_path(safe_path);
    return res;
}
int vfs__rename(const char *old_path, const char *new_path)
{
    if (!is_vfs_path_valid(new_path))
        return -err_inval;
    char safe_old[256];
    char safe_new[256];
    vfs__norm_task_path(old_path, vfs__fetch_cur_cwd(), safe_old, 256);
    vfs__norm_task_path(new_path, vfs__fetch_cur_cwd(), safe_new, 256);
    const char *rel_old = 0;
    const char *rel_new = 0;
    struct vfs_mount *m1 = vfs__resolve_mount(safe_old, &rel_old);
    struct vfs_mount *m2 = vfs__resolve_mount(safe_new, &rel_new);
    if (!m1 || !m2)
        return -err_noent;
    if (m1 != m2)
        return -err_xdev;
    if (!m1->ops_ || !m1->ops_->rename_)
        return -err_rofs;
    if (vfs__check_dac_write(safe_old) != 0 || vfs__check_dac_write(safe_new) != 0)
        return -err_acces;
    int res = m1->ops_->rename_(m1, rel_old, rel_new);
    if (res == 0)
    {
        elf__exec_cache_inval_path(safe_old);
        elf__exec_cache_inval_path(safe_new);
    }
    return res;
}
int vfs__stat(const char *path, struct stat *out_st)
{
    if (!out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->stat_)
        return -err_nosys;
    int res = m->ops_->stat_(m, rel_path, out_st);
    if (res == 0 && out_st->st_dev_ == 0)
        out_st->st_dev_ = (u32)(m->drive_ + 1);
    return res;
}
int vfs__lstat(const char *path, struct stat *out_st)
{
    if (!out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_)
        return -err_nosys;
    int res = m->ops_->lstat_ ? m->ops_->lstat_(m, rel_path, out_st) : (m->ops_->stat_ ? m->ops_->stat_(m, rel_path, out_st) : -err_nosys);
    if (res == 0 && out_st->st_dev_ == 0)
        out_st->st_dev_ = (u32)(m->drive_ + 1);
    return res;
}
int vfs__link(const char *old_path, const char *new_path)
{
    if (!old_path || !new_path || !is_vfs_path_valid(new_path))
        return -err_inval;
    char safe_old[256];
    char safe_new[256];
    vfs__norm_task_path(old_path, vfs__fetch_cur_cwd(), safe_old, 256);
    vfs__norm_task_path(new_path, vfs__fetch_cur_cwd(), safe_new, 256);
    const char *rel_old = 0;
    const char *rel_new = 0;
    struct vfs_mount *m1 = vfs__resolve_mount(safe_old, &rel_old);
    struct vfs_mount *m2 = vfs__resolve_mount(safe_new, &rel_new);
    if (!m1 || !m2)
        return -err_noent;
    if (m1 != m2)
        return -err_xdev;
    if (!m1->ops_ || !m1->ops_->link_)
        return -err_rofs;
    if (vfs__check_dac_read(safe_old) != 0 || vfs__check_dac_write(safe_new) != 0)
        return -err_acces;
    return m1->ops_->link_(m1, rel_old, rel_new);
}
int vfs__symlink(const char *target, const char *link_path)
{
    if (!target || !link_path || !is_vfs_path_valid(link_path))
        return -err_inval;
    char safe_link[256];
    vfs__norm_task_path(link_path, vfs__fetch_cur_cwd(), safe_link, 256);
    const char *rel_link = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_link, &rel_link);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->symlink_)
        return -err_rofs;
    if (vfs__check_dac_write(safe_link) != 0)
        return -err_acces;
    return m->ops_->symlink_(m, target, rel_link);
}
int vfs__readlink(const char *path, char *out_buf, int max_len)
{
    if (!path || !out_buf || max_len <= 0)
        return -err_inval;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    if (vfs__check_dac_read(safe_path) != 0)
        return -err_acces;
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->readlink_)
        return -err_inval;
    return m->ops_->readlink_(m, rel_path, out_buf, max_len);
}
int vfs__fstat(int fd, struct stat *out_st)
{
    if (!out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    if (fd < 0 || fd >= MAX_FD)
        return -err_badf;
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
    {
        if (fd >= 0 && fd <= 2)
        {
            out_st->mode_ = 0020620;
            out_st->st_dev_ = 1;
            out_st->st_ino_ = (u32)(fd + 1);
            return 0;
        }
        return -err_badf;
    }
    out_st->size_ = node->size_;
    out_st->is_dir_ = (node->mode_ & 0040000) ? 1 : 0;
    out_st->mode_ = node->mode_ ? node->mode_ : (node->is_socket_ ? 0140600U : (node->is_pty_ ? 0020620U : 0100644U));
    out_st->uid_ = node->uid_;
    out_st->gid_ = node->gid_;
    out_st->mtime_ = node->mtime_;
    out_st->st_dev_ = node->dev_ ? node->dev_ : 1;
    out_st->st_ino_ = node->inode_;
    vfs__rel_node(node);
    return 0;
}
void vfs__sync(void)
{
    bcache__flush();
}
int vfs__chmod(const char *path, u32 mode)
{
    if (!path)
        return -err_inval;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->chmod_)
        return -err_rofs;
    return m->ops_->chmod_(m, rel_path, mode);
}
int vfs__fchmod(int fd, u32 mode)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if (node->is_pty_)
    {
        if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0 &&
            (u32)cur_task->euid_ != node->uid_)
        {
            vfs__rel_node(node);
            return -err_perm;
        }
        node->mode_ = (node->mode_ & ~07777U) | (mode & 07777U);
        vfs__rel_node(node);
        return 0;
    }
    if (node->vfs_path_[0] == '\0')
    {
        vfs__rel_node(node);
        return -err_rofs;
    }
    int res = vfs__chmod(node->vfs_path_, mode);
    if (res == 0)
        node->mode_ = (node->mode_ & ~07777U) | (mode & 07777U);
    vfs__rel_node(node);
    return res;
}
int vfs__chown(const char *path, u32 uid, u32 gid)
{
    if (!path)
        return -err_inval;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->chown_)
        return -err_rofs;
    return m->ops_->chown_(m, rel_path, uid, gid);
}
int vfs__fchown(int fd, u32 uid, u32 gid)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if (node->is_pty_)
    {
        if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        {
            vfs__rel_node(node);
            return -err_perm;
        }
        node->uid_ = uid;
        node->gid_ = gid;
        vfs__rel_node(node);
        return 0;
    }
    if (node->vfs_path_[0] == '\0')
    {
        vfs__rel_node(node);
        return -err_rofs;
    }
    int res = vfs__chown(node->vfs_path_, uid, gid);
    if (res == 0)
    {
        node->uid_ = uid;
        node->gid_ = gid;
    }
    vfs__rel_node(node);
    return res;
}
int vfs__getflags(const char *path, u32 *out_flags)
{
    if (!path || !out_flags)
        return -err_inval;
    *out_flags = 0;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->get_flags_)
    {
        struct stat st;
        return vfs__stat(safe_path, &st);
    }
    return m->ops_->get_flags_(m, rel_path, out_flags);
}
int vfs__setflags(const char *path, u32 flags)
{
    if (!path)
        return -err_inval;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->set_flags_)
        return -err_rofs;
    return m->ops_->set_flags_(m, rel_path, flags);
}
int vfs__utime(const char *path, u32 atime, u32 mtime)
{
    if (!path)
        return -err_inval;
    char safe_path[256];
    vfs__norm_task_path(path, vfs__fetch_cur_cwd(), safe_path, 256);
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->utime_)
        return -err_rofs;
    return m->ops_->utime_(m, rel_path, atime, mtime);
}

// end