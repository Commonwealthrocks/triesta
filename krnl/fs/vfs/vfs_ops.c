// vfs_ops.c
// last updated: 27/12/2026
#include "vfs_internal.h"
#include "posix/errno.h"
#include "core/io.h"
#include "dlib/string.h"
#include "drivers/bcache.h"
#include "fs/ext2.h"
#include "fs/ext4.h"
#include "fs/path_handler.h"
#include "mm/heap.h"
#include "mm/page_cache.h"
#include "exec/elf.h"
extern volatile u64 timer_ticks__;
static smp_spinlock_t vfs_cmos_lock__ = SMP_SPINLOCK_INIT;
static bool has_vfs_time__ = false;
static u32 vfs_unix_base__ = 0;
static u64 vfs_tick_base__ = 0;
static u32 vfs_cmos_read(u8 reg)
{
    outb(0x70, reg);
    return inb(0x71);
}
static u32 vfs_read_cmos_unix_time(void)
{
    while (vfs_cmos_read(0x0A) & 0x80)
        ;
    u32 sec = vfs_cmos_read(0x00);
    u32 min = vfs_cmos_read(0x02);
    u32 hr = vfs_cmos_read(0x04);
    u32 day = vfs_cmos_read(0x07);
    u32 mon = vfs_cmos_read(0x08);
    u32 yr = vfs_cmos_read(0x09);
    u32 stb = vfs_cmos_read(0x0B);
    if (!(stb & 0x04))
    {
        sec = (sec & 0x0F) + ((sec >> 4) * 10);
        min = (min & 0x0F) + ((min >> 4) * 10);
        hr = ((hr & 0x0F) + (((hr & 0x70) >> 4) * 10)) | (hr & 0x80);
        day = (day & 0x0F) + ((day >> 4) * 10);
        mon = (mon & 0x0F) + ((mon >> 4) * 10);
        yr = (yr & 0x0F) + ((yr >> 4) * 10);
    }
    if (!(stb & 0x02) && (hr & 0x80))
        hr = ((hr & 0x7F) + 12) % 24;
    yr += 2000;
    if (mon < 1 || mon > 12 || day < 1 || day > 31)
        return (u32)(timer_ticks__ / 250);
    static const u32 mdays[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    u32 y = yr;
    u32 leap_days = (y - 1969) / 4 - (y - 1901) / 100 + (y - 1601) / 400;
    u32 is_leap = (((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0)) && (mon > 2)) ? 1U : 0U;
    u32 days = (y - 1970) * 365 + leap_days + mdays[mon - 1] + (day - 1) + is_leap;
    return days * 86400U + hr * 3600U + min * 60U + sec;
}
u32 vfs__fetch_unix_time(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&vfs_cmos_lock__, &flags);
    u64 now_ticks = timer_ticks__;
    if (!has_vfs_time__ || (now_ticks - vfs_tick_base__) >= (250ULL * 60ULL))
    {
        vfs_unix_base__ = vfs_read_cmos_unix_time();
        vfs_tick_base__ = now_ticks;
        has_vfs_time__ = true;
    }
    u32 res = vfs_unix_base__ + (u32)((now_ticks - vfs_tick_base__) / 250ULL);
    spin_unlock_irqrestore(&vfs_cmos_lock__, flags);
    return res;
}
static char cur_cwd__[VFS_PATH_MAX] = "/Users/Common";
char *vfs__fetch_cur_cwd(void)
{
    if (cur_task && cur_task->cwd_[0] != '\0')
        return cur_task->cwd_;
    return cur_cwd__;
}
static void split_parent_virt(const char *safe_accum, char *out_parent, int cap)
{
    const char *virt = safe_accum;
    if (cur_task && cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0')
    {
        usize rlen = strlen(cur_task->root_dir_);
        if (vfs__strncasecmp(safe_accum, cur_task->root_dir_, rlen) == 0 && (safe_accum[rlen] == '/' || safe_accum[rlen] == '\0'))
            virt = safe_accum[rlen] ? (safe_accum + rlen) : "/";
    }
    strncpy(out_parent, virt, (usize)(cap - 1));
    out_parent[cap - 1] = '\0';
    int len = (int)strlen(out_parent);
    while (len > 1 && out_parent[len - 1] == '/')
        out_parent[--len] = '\0';
    while (len > 0 && out_parent[len - 1] != '/')
        len--;
    if (len > 1)
        out_parent[len - 1] = '\0';
    else
    {
        out_parent[0] = '/';
        out_parent[1] = '\0';
    }
}
static bool has_trailing_slash(const char *path)
{
    if (!path || !path[0])
        return false;
    usize len = strlen(path);
    if (len == 1 && path[0] == '/')
        return false;
    if (len == 3 && path[1] == ':' && path[2] == '/')
        return false;
    return path[len - 1] == '/';
}
static int check_dot_leaf(const char *path)
{
    if (!path || !path[0])
        return 0;
    usize len = strlen(path);
    while (len > 1 && path[len - 1] == '/')
        len--;
    if (len == 1 && path[0] == '.')
        return 1;
    if (len >= 2 && path[len - 1] == '.' && path[len - 2] == '/')
        return 1;
    if (len == 2 && path[0] == '.' && path[1] == '.')
        return 2;
    if (len >= 3 && path[len - 1] == '.' && path[len - 2] == '.' && path[len - 3] == '/')
        return 2;
    return 0;
}
static int vfs__resolve_canon_ex(const char *path, bool follow_last, char *out_safe, int safe_cap, bool *out_need_dir)
{
    if (out_need_dir)
        *out_need_dir = false;
    if (!path || !out_safe || safe_cap < 4)
        return -err_inval;
    if (path[0] == '\0')
        return -err_noent;
    bool is_need_dir = has_trailing_slash(path);
    bool eff_follow = follow_last || is_need_dir;
    char *cur_safe = vfs__path_alloc();
    if (!cur_safe)
        return -err_nomem;
    int nrc = vfs__norm_task_path(path, vfs__fetch_cur_cwd(), cur_safe, VFS_PATH_MAX);
    if (nrc < 0)
    {
        vfs__path_free(cur_safe);
        return nrc;
    }
    {
        const char *fast_rel = 0;
        struct vfs_mount *fm = vfs__resolve_mount_ref(cur_safe, &fast_rel);
        if (fm)
        {
            bool is_fast_hit = false;
            if (fm->ops_ && fm->ops_->name_)
            {
                if (strcmp(fm->ops_->name_, "ext2") == 0)
                    is_fast_hit = is_ext2_canon_cached(fm, fast_rel, eff_follow);
                else if (strcmp(fm->ops_->name_, "ext4") == 0)
                    is_fast_hit = is_ext4_canon_cached(fm, fast_rel, eff_follow);
            }
            vfs__mount_dec_ref(fm);
            if (is_fast_hit)
            {
                if ((int)strlen(cur_safe) >= safe_cap)
                {
                    vfs__path_free(cur_safe);
                    return -err_nametoolong;
                }
                strncpy(out_safe, cur_safe, (usize)(safe_cap - 1));
                out_safe[safe_cap - 1] = '\0';
                if (out_need_dir)
                    *out_need_dir = is_need_dir;
                vfs__path_free(cur_safe);
                return 0;
            }
        }
    }
    char *accum = vfs__path_alloc();
    if (!accum)
    {
        vfs__path_free(cur_safe);
        return -err_nomem;
    }
    char *target = 0;
    char *next_virt = 0;
    char *parent_virt = 0;
    int rc = -err_loop;
    for (int depth = 0; depth <= VFS_MAX_SYMLINK_DEPTH; depth++)
    {
        accum[0] = '/';
        accum[1] = '\0';
        int alen = 1;
        const char *p = cur_safe;
        while (*p == '/')
            p++;
        bool restarted = false;
        while (*p)
        {
            char token[256];
            int tlen = 0;
            while (*p && *p != '/' && tlen < 255)
                token[tlen++] = *p++;
            if (*p && *p != '/')
            {
                rc = -err_nametoolong;
                goto done;
            }
            token[tlen] = '\0';
            while (*p == '/')
                p++;
            bool is_last = (*p == '\0');
            if (alen + tlen + (alen > 1 ? 1 : 0) >= VFS_PATH_MAX)
            {
                rc = -err_nametoolong;
                goto done;
            }
            if (alen > 1)
                accum[alen++] = '/';
            for (int i = 0; i < tlen; i++)
                accum[alen++] = token[i];
            accum[alen] = '\0';
            if (!is_last || eff_follow)
            {
                const char *rel_p = 0;
                struct vfs_mount *m = vfs__resolve_mount_ref(accum, &rel_p);
                if (m)
                {
                    if (m->ops_ && m->ops_->lstat_ && m->ops_->readlink_)
                    {
                        struct stat st;
                        memset(&st, 0, sizeof(st));
                        if (m->ops_->lstat_(m, rel_p, &st) == 0 && (st.mode_ & 0170000U) == 0120000U)
                        {
                            if (depth == VFS_MAX_SYMLINK_DEPTH)
                            {
                                vfs__mount_dec_ref(m);
                                rc = -err_loop;
                                goto done;
                            }
                            if (!target)
                            {
                                target = vfs__path_alloc();
                                next_virt = vfs__path_alloc();
                                parent_virt = vfs__path_alloc();
                                if (!target || !next_virt || !parent_virt)
                                {
                                    vfs__mount_dec_ref(m);
                                    rc = -err_nomem;
                                    goto done;
                                }
                            }
                            int rl = m->ops_->readlink_(m, rel_p, target, VFS_PATH_MAX - 1);
                            vfs__mount_dec_ref(m);
                            if (rl < 0)
                            {
                                rc = rl;
                                goto done;
                            }
                            if (rl >= VFS_PATH_MAX)
                                rl = VFS_PATH_MAX - 1;
                            target[rl] = '\0';
                            if (is_last && has_trailing_slash(target))
                                is_need_dir = true;
                            if (target[0] == '/')
                            {
                                strncpy(next_virt, target, (usize)(VFS_PATH_MAX - 1));
                                next_virt[VFS_PATH_MAX - 1] = '\0';
                            }
                            else
                            {
                                split_parent_virt(accum, parent_virt, VFS_PATH_MAX);
                                usize pl = strlen(parent_virt);
                                usize tl = strlen(target);
                                if (pl + tl + 2 >= (usize)VFS_PATH_MAX)
                                {
                                    rc = -err_nametoolong;
                                    goto done;
                                }
                                strcpy(next_virt, parent_virt);
                                if (pl > 1 || parent_virt[0] != '/')
                                    strcat(next_virt, "/");
                                strcat(next_virt, target);
                            }
                            if (!is_last)
                            {
                                usize nl = strlen(next_virt);
                                usize rl_rem = strlen(p);
                                if (nl + 1 + rl_rem >= (usize)VFS_PATH_MAX)
                                {
                                    rc = -err_nametoolong;
                                    goto done;
                                }
                                strcat(next_virt, "/");
                                strcat(next_virt, p);
                            }
                            int snrc = vfs__norm_task_path(next_virt, "/", cur_safe, VFS_PATH_MAX);
                            if (snrc < 0)
                            {
                                rc = snrc;
                                goto done;
                            }
                            restarted = true;
                            break;
                        }
                    }
                    vfs__mount_dec_ref(m);
                }
            }
        }
        if (!restarted)
        {
            if ((int)strlen(cur_safe) >= safe_cap)
            {
                rc = -err_nametoolong;
                goto done;
            }
            strncpy(out_safe, cur_safe, (usize)(safe_cap - 1));
            out_safe[safe_cap - 1] = '\0';
            if (out_need_dir)
                *out_need_dir = is_need_dir;
            rc = 0;
            goto done;
        }
    }
done:
    vfs__path_free(parent_virt);
    vfs__path_free(next_virt);
    vfs__path_free(target);
    vfs__path_free(accum);
    vfs__path_free(cur_safe);
    return rc;
}
int vfs__resolve_canon(const char *path, bool follow_last, char *out_safe, int safe_cap)
{
    return vfs__resolve_canon_ex(path, follow_last, out_safe, safe_cap, 0);
}
static int vfs__open_inner(const char *safe_path, int flags, bool is_need_dir, bool follow_last, bool is_excl)
{
    if (!is_vfs_path_valid(safe_path))
        return -err_inval;
    if (vfs__check_dac_read(safe_path) != 0)
        return -err_acces;
    bool is_write_open = (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND)) != 0;
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->open_node_)
    {
        vfs__mount_dec_ref(m);
        return -err_nosys;
    }
    if (is_need_dir)
    {
        struct stat tst;
        int ts = m->ops_->stat_ ? m->ops_->stat_(m, rel_path, &tst) : -err_notdir;
        if (ts < 0)
        {
            vfs__mount_dec_ref(m);
            if (ts == -err_noent && (flags & O_CREAT))
                return -err_isdir;
            return ts;
        }
        if (!tst.is_dir_)
        {
            vfs__mount_dec_ref(m);
            return -err_notdir;
        }
        if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_CREAT))
        {
            vfs__mount_dec_ref(m);
            return -err_isdir;
        }
    }
    if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_CREAT))
    {
        struct stat dst;
        int ds = -err_noent;
        if (!follow_last && m->ops_->lstat_)
            ds = m->ops_->lstat_(m, rel_path, &dst);
        else if (m->ops_->stat_)
            ds = m->ops_->stat_(m, rel_path, &dst);
        if (ds == 0 && dst.is_dir_)
        {
            vfs__mount_dec_ref(m);
            return is_excl ? -err_exist : -err_isdir;
        }
    }
    if (is_write_open)
    {
        int werr = vfs__check_dac_write(safe_path);
        if (werr != 0)
        {
            vfs__mount_dec_ref(m);
            return werr;
        }
    }
    if (is_write_open && (m->flags_ & MNT_RDONLY))
    {
        vfs__mount_dec_ref(m);
        return -err_rofs;
    }
    if (flags & O_DIRECTORY)
    {
        struct stat st;
        int sres = -err_notdir;
        if ((flags & O_NOFOLLOW) && !is_need_dir && m->ops_->lstat_)
        {
            sres = m->ops_->lstat_(m, rel_path, &st);
            if (sres == 0 && (st.mode_ & 0170000U) == 0120000U)
            {
                vfs__mount_dec_ref(m);
                return -err_loop;
            }
        }
        else if (m->ops_->stat_)
        {
            sres = m->ops_->stat_(m, rel_path, &st);
        }
        if (sres < 0)
        {
            vfs__mount_dec_ref(m);
            return sres;
        }
        if (!st.is_dir_)
        {
            vfs__mount_dec_ref(m);
            return -err_notdir;
        }
    }
    struct vfs_node *node = 0;
    int res = m->ops_->open_node_(m, rel_path, flags, &node);
    if (res < 0 || !node)
    {
        vfs__mount_dec_ref(m);
        return (res < 0) ? res : -err_noent;
    }
    if (flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND))
    {
        elf__exec_cache_inval_path(safe_path);
        elf__dyn_cache_inval_path(safe_path);
    }
    node->mount_ = m;
    node->refcount_ = 1;
    node->flags_ = (u32)(flags & (3 | O_APPEND | O_NONBLOCK));
    vfs__node_set_path(node, safe_path);
    node->dev_ = m->mount_id_ ? m->mount_id_ : 1U;
    if ((flags & (O_WRONLY | O_RDWR | O_TRUNC | O_APPEND)) && node->inode_)
    {
        elf__exec_cache_inval_ino(node->dev_, node->inode_);
        elf__dyn_cache_inval_ino(node->dev_, node->inode_);
        posix__hash_cache_inval_ino(node->dev_, node->inode_);
    }
    if ((flags & O_TRUNC) && node->inode_)
        page_cache__truncate(node->dev_, node->inode_, 0);
    if (flags & O_APPEND)
        node->position_ = node->size_;
    int fd = vfs__install_fd(node, (flags & O_CLOEXEC) ? FD_CLOEXEC : 0);
    if (fd < 0)
    {
        if (node->close_)
            node->close_(node);
        vfs__mount_dec_ref(m);
        if (node->vfs_path_)
            mfree_kern(node->vfs_path_);
        mfree_kern(node);
        return fd;
    }
    return fd;
}
int vfs__open(const char *path, int flags)
{
    if (!path)
        return -err_inval;
    if (path[0] == '\0')
        return -err_noent;
    if ((flags & 3) == 3)
        return -err_inval;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    bool is_excl = ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL));
    bool follow_last = !(flags & O_NOFOLLOW) && !is_excl;
    bool is_need_dir = false;
    int cres = vfs__resolve_canon_ex(path, follow_last, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    int fd = vfs__open_inner(safe_path, flags, is_need_dir, follow_last, is_excl);
    vfs__path_free(safe_path);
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
int vfs__read_node(struct vfs_node *node, u8 *buf, int count)
{
    if (!node)
        return -err_badf;
    if (!buf || count < 0)
        return -err_inval;
    if ((node->flags_ & 3) == O_WRONLY)
        return -err_badf;
    if ((node->mode_ & 0xF000) == 0040000)
        return -err_isdir;
    if (!node->read_)
        return -err_inval;
    if (count == 0)
        return 0;
    bool is_stream = node->is_socket_ || node->is_pty_ || node->poll_ != 0 ||
                     (node->mode_ & 0170000U) == 0010000U;
    u64 read_off = 0;
    if (!is_stream)
    {
        kmutex__lock(&node->io_lock__);
        read_off = node->position_;
        kmutex__unlock(&node->io_lock__);
    }
    int read_bytes = node->read_(node, read_off, (u32)count, buf);
    if (read_bytes > 0 && !node->is_socket_ && !node->is_pty_)
    {
        if (node->inode_)
            page_cache__sync_read(node->dev_, node->inode_, read_off, (u32)read_bytes, buf);
        if (!is_stream)
        {
            kmutex__lock(&node->io_lock__);
            node->position_ += (u64)read_bytes;
            kmutex__unlock(&node->io_lock__);
        }
    }
    return read_bytes;
}
int vfs__node_pread(struct vfs_node *node, u64 off, u8 *buf, int count)
{
    if (!node || !buf || count < 0)
        return -err_inval;
    if ((node->flags_ & 3) == O_WRONLY)
        return -err_badf;
    if ((node->mode_ & 0xF000) == 0040000)
        return -err_isdir;
    if (!node->read_)
        return -err_inval;
    if (count == 0)
        return 0;
    int read_bytes = node->read_(node, off, (u32)count, buf);
    if (read_bytes > 0 && !node->is_socket_ && !node->is_pty_ && node->inode_)
        page_cache__sync_read(node->dev_, node->inode_, off, (u32)read_bytes, buf);
    return read_bytes;
}
int vfs__node_stat(struct vfs_node *node, struct stat *out_st)
{
    if (!node || !out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    if (node->stat_)
    {
        int rc = node->stat_(node, out_st);
        if (rc == 0)
        {
            out_st->st_dev_ = node->dev_ ? node->dev_ : 1U;
            return 0;
        }
    }
    out_st->size_ = node->size_;
    out_st->mode_ = node->mode_ ? node->mode_ : (node->is_socket_ ? 0140600U : (node->is_pty_ ? 0020620U : 0100644U));
    out_st->is_dir_ = ((out_st->mode_ & 0170000U) == 0040000U) ? 1 : 0;
    out_st->uid_ = node->uid_;
    out_st->gid_ = node->gid_;
    out_st->mtime_ = node->mtime_;
    out_st->st_dev_ = node->dev_ ? node->dev_ : 1U;
    out_st->st_ino_ = node->inode_;
    out_st->st_nlink_ = out_st->is_dir_ ? 2U : 1U;
    return 0;
}
int vfs__read(int fd, u8 *buf, int count)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    int read_bytes = vfs__read_node(node, buf, count);
    vfs__rel_node(node);
    return read_bytes;
}
int vfs__write_node(struct vfs_node *node, const u8 *buf, int count)
{
    if (!node)
        return -err_badf;
    if (!buf || count < 0)
        return -err_inval;
    if ((node->flags_ & (O_WRONLY | O_RDWR)) == 0)
        return -err_badf;
    if (node->mount_ && (node->mount_->flags_ & MNT_RDONLY))
        return -err_rofs;
    if (!node->write_)
        return -err_inval;
    if (count == 0)
        return 0;
    bool is_stream = node->is_socket_ || node->is_pty_ || node->poll_ != 0 || (node->mode_ & 0170000U) == 0010000U || (node->mode_ & 0170000U) == 0020000U;
    if (is_stream)
    {
        u64 write_off = node->position_;
        return node->write_(node, write_off, (u32)count, buf);
    }
    kmutex__lock(&node->io_lock__);
    if (node->flags_ & O_APPEND)
    {
        if (node->stat_)
        {
            struct stat cur_st;
            if (node->stat_(node, &cur_st) == 0)
                node->size_ = cur_st.size_;
        }
        node->position_ = node->size_;
    }
    u64 write_off = node->position_;
    int written_bytes = node->write_(node, write_off, (u32)count, buf);
    if (written_bytes > 0)
    {
        node->position_ += (u64)written_bytes;
        if (node->position_ > node->size_)
            node->size_ = node->position_;
    }
    kmutex__unlock(&node->io_lock__);
    if (written_bytes > 0 && node->inode_)
    {
        page_cache__sync_write(node->dev_, node->inode_, write_off, (u32)written_bytes, buf);
        elf__exec_cache_inval_ino(node->dev_, node->inode_);
        elf__dyn_cache_inval_ino(node->dev_, node->inode_);
        posix__hash_cache_inval_ino(node->dev_, node->inode_);
    }
    return written_bytes;
}
int vfs__write(int fd, const u8 *buf, int count)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    int written_bytes = vfs__write_node(node, buf, count);
    vfs__rel_node(node);
    return written_bytes;
}
int vfs__pread_node(struct vfs_node *node, u8 *buf, int count, u64 off)
{
    if (!node)
        return -err_badf;
    if (!buf || count < 0)
        return -err_inval;
    if ((node->flags_ & 3) == O_WRONLY)
        return -err_badf;
    if ((node->mode_ & 0170000U) == 0040000U)
        return -err_isdir;
    bool is_stream = node->is_socket_ || node->is_pty_ || node->poll_ != 0 || (node->mode_ & 0170000U) == 0010000U || (node->mode_ & 0170000U) == 0020000U;
    if (is_stream)
        return -err_spipe;
    if (!node->read_)
        return -err_inval;
    if (count == 0)
        return 0;
    return node->read_(node, off, (u32)count, buf);
}
int vfs__pwrite_node(struct vfs_node *node, const u8 *buf, int count, u64 off)
{
    if (!node)
        return -err_badf;
    if (!buf || count < 0)
        return -err_inval;
    if ((node->flags_ & (O_WRONLY | O_RDWR)) == 0)
        return -err_badf;
    if (node->mount_ && (node->mount_->flags_ & MNT_RDONLY))
        return -err_rofs;
    bool is_stream = node->is_socket_ || node->is_pty_ || node->poll_ != 0 || (node->mode_ & 0170000U) == 0010000U || (node->mode_ & 0170000U) == 0020000U;
    if (is_stream)
        return -err_spipe;
    if (!node->write_)
        return -err_inval;
    if (count == 0)
        return 0;
    kmutex__lock(&node->io_lock__);
    int written_bytes = node->write_(node, off, (u32)count, buf);
    if (written_bytes > 0 && off + (u64)written_bytes > node->size_)
        node->size_ = off + (u64)written_bytes;
    kmutex__unlock(&node->io_lock__);
    if (written_bytes > 0 && node->inode_)
    {
        page_cache__sync_write(node->dev_, node->inode_, off, (u32)written_bytes, buf);
        elf__exec_cache_inval_ino(node->dev_, node->inode_);
        elf__dyn_cache_inval_ino(node->dev_, node->inode_);
        posix__hash_cache_inval_ino(node->dev_, node->inode_);
    }
    return written_bytes;
}
i64 vfs__seek2(int fd, i64 off, int whence)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    if (node->is_pty_ || node->is_socket_ || node->poll_ != 0 || (node->mode_ & 0170000) == 0010000)
    {
        vfs__rel_node(node);
        return -err_spipe;
    }
    kmutex__lock(&node->io_lock__);
    i64 base = 0;
    if (whence == SEEK_SET)
        base = 0;
    else if (whence == SEEK_CUR)
        base = (i64)node->position_;
    else if (whence == SEEK_END)
    {
        if (node->stat_)
        {
            struct stat cur_st;
            if (node->stat_(node, &cur_st) == 0)
                node->size_ = cur_st.size_;
        }
        base = (i64)node->size_;
    }
    else
    {
        kmutex__unlock(&node->io_lock__);
        vfs__rel_node(node);
        return -err_inval;
    }
    if (off > 0 && base > 0x7FFFFFFFFFFFFFFFLL - off)
    {
        kmutex__unlock(&node->io_lock__);
        vfs__rel_node(node);
        return -err_overflow;
    }
    i64 target = base + off;
    if (target < 0)
    {
        kmutex__unlock(&node->io_lock__);
        vfs__rel_node(node);
        return -err_inval;
    }
    node->position_ = (u64)target;
    kmutex__unlock(&node->io_lock__);
    vfs__rel_node(node);
    return target;
}
int vfs__seek(int fd, int off)
{
    struct vfs_node *node = vfs__get_fd(fd);
    if (!node)
        return -err_badf;
    kmutex__lock(&node->io_lock__);
    if (off < 0)
        off = 0;
    if ((u64)off > node->size_)
        off = (node->size_ > 0x7FFFFFFFULL) ? 0x7FFFFFFF : (int)node->size_;
    node->position_ = (u64)off;
    kmutex__unlock(&node->io_lock__);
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
    if (node->mount_ && (node->mount_->flags_ & MNT_RDONLY))
    {
        vfs__rel_node(node);
        return -err_rofs;
    }
    if (!node->truncate_)
    {
        vfs__rel_node(node);
        return -err_inval;
    }
    int res = node->truncate_(node, length);
    if (res == 0 && node->inode_)
    {
        page_cache__truncate(node->dev_, node->inode_, length);
        elf__exec_cache_inval_ino(node->dev_, node->inode_);
        elf__dyn_cache_inval_ino(node->dev_, node->inode_);
        posix__hash_cache_inval_ino(node->dev_, node->inode_);
    }
    vfs__rel_node(node);
    return res;
}
static void vfs_merge_mount_subdirs(const char *dir_path, struct vfs_dirent *out_entries, int *cnt, int max_entries)
{
    if (!dir_path || !out_entries || !cnt || *cnt < 0 || *cnt >= max_entries)
        return;
    struct vfs_mount *mounts[64];
    int mcnt = vfs__fetch_mounts_ref(mounts, 64);
    usize dlen = strlen(dir_path);
    for (int i = 0; i < mcnt && *cnt < max_entries; i++)
    {
        const char *mp = mounts[i]->mount_point_;
        const char *child = 0;
        if (dlen == 1 && dir_path[0] == '/')
        {
            if (mp[0] != '/' || mp[1] == '\0')
                continue;
            child = mp + 1;
        }
        else if (vfs__strncasecmp(mp, dir_path, dlen) == 0 && mp[dlen] == '/' && mp[dlen + 1] != '\0')
        {
            child = mp + dlen + 1;
        }
        else
        {
            continue;
        }
        bool has_slash = false;
        for (const char *c = child; *c; c++)
        {
            if (*c == '/')
            {
                has_slash = true;
                break;
            }
        }
        if (has_slash)
            continue;
        bool exists = false;
        for (int j = 0; j < *cnt; j++)
        {
            if (vfs__strcasecmp(out_entries[j].name_, child) == 0)
            {
                exists = true;
                break;
            }
        }
        if (!exists)
        {
            strncpy(out_entries[*cnt].name_, child, sizeof(out_entries[*cnt].name_) - 1);
            out_entries[*cnt].name_[sizeof(out_entries[*cnt].name_) - 1] = '\0';
            out_entries[*cnt].size_ = 0;
            out_entries[*cnt].is_dir_ = true;
            (*cnt)++;
        }
    }
    for (int i = 0; i < mcnt; i++)
        vfs__mount_dec_ref(mounts[i]);
}
int vfs__readdir_off(const char *path, u64 offset, struct vfs_dirent *out_entries, int max_entries)
{
    if (!path || !out_entries || max_entries <= 0)
        return -err_inval;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon(path, true, safe_path, VFS_PATH_MAX);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    if (vfs__check_dac_read(safe_path) != 0)
    {
        vfs__path_free(safe_path);
        return -err_acces;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
    {
        vfs__path_free(safe_path);
        return -err_noent;
    }
    int cnt = -err_nosys;
    if (m->ops_ && m->ops_->readdir_off_)
    {
        cnt = m->ops_->readdir_off_(m, rel_path, offset, out_entries, max_entries);
        vfs__mount_dec_ref(m);
        if (cnt >= 0 && offset == 0)
            vfs_merge_mount_subdirs(safe_path, out_entries, &cnt, max_entries);
        vfs__path_free(safe_path);
        return cnt;
    }
    if (!m->ops_ || !m->ops_->readdir_)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return -err_nosys;
    }
    if (offset == 0)
    {
        cnt = m->ops_->readdir_(m, rel_path, out_entries, max_entries);
        vfs__mount_dec_ref(m);
        if (cnt >= 0)
            vfs_merge_mount_subdirs(safe_path, out_entries, &cnt, max_entries);
        vfs__path_free(safe_path);
        return cnt;
    }
    if (offset >= 1024ULL)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return 0;
    }
    int want = (int)offset + max_entries;
    if (want > 1024)
        want = 1024;
    struct vfs_dirent *tmp = (struct vfs_dirent *)malloc_kern(sizeof(struct vfs_dirent) * (usize)want);
    if (!tmp)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return -err_nomem;
    }
    cnt = m->ops_->readdir_(m, rel_path, tmp, want);
    vfs__mount_dec_ref(m);
    if (cnt < 0)
    {
        mfree_kern(tmp);
        vfs__path_free(safe_path);
        return cnt;
    }
    vfs_merge_mount_subdirs(safe_path, tmp, &cnt, want);
    vfs__path_free(safe_path);
    if ((u64)cnt <= offset)
    {
        mfree_kern(tmp);
        return 0;
    }
    int out_n = cnt - (int)offset;
    if (out_n > max_entries)
        out_n = max_entries;
    memcpy(out_entries, tmp + offset, sizeof(struct vfs_dirent) * (usize)out_n);
    mfree_kern(tmp);
    return out_n;
}
int vfs__readdir(const char *path, struct vfs_dirent *out_entries, int max_entries)
{
    return vfs__readdir_off(path, 0, out_entries, max_entries);
}
int vfs__chdir(const char *path)
{
    if (!path)
        return -err_inval;
    if (path[0] == '\0')
        return -err_noent;
    char *cwd = vfs__fetch_cur_cwd();
    char *safe_path = vfs__path_alloc();
    char *final_cwd = vfs__path_alloc();
    char *rel_canon = vfs__path_alloc();
    if (!safe_path || !final_cwd || !rel_canon)
    {
        vfs__path_free(safe_path);
        vfs__path_free(final_cwd);
        vfs__path_free(rel_canon);
        return -err_nomem;
    }
    int rc = 0;
    int cres = vfs__resolve_canon(path, true, safe_path, VFS_PATH_MAX);
    if (cres < 0)
    {
        rc = cres;
        goto out;
    }
    bool is_chrooted = (cur_task && cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0');
    const char *virt_resolved = safe_path;
    if (is_chrooted)
    {
        usize rlen = strlen(cur_task->root_dir_);
        if (vfs__strncasecmp(safe_path, cur_task->root_dir_, rlen) == 0 && (safe_path[rlen] == '/' || safe_path[rlen] == '\0'))
            virt_resolved = safe_path[rlen] ? (safe_path + rlen) : "/";
    }
    if (virt_resolved[0] == '/' && virt_resolved[1] == '\0')
    {
        cwd[0] = '/';
        cwd[1] = '\0';
        goto out;
    }
    struct stat st;
    int sres = vfs__stat_abs(safe_path, &st);
    if (sres != 0)
    {
        rc = sres;
        goto out;
    }
    if (!st.is_dir_)
    {
        rc = -err_notdir;
        goto out;
    }
    int ares = vfs__access_abs(safe_path, 1);
    if (ares != 0)
    {
        rc = ares;
        goto out;
    }
    strncpy(final_cwd, virt_resolved, (usize)(VFS_PATH_MAX - 1));
    final_cwd[VFS_PATH_MAX - 1] = '\0';
    if (!is_chrooted)
    {
        const char *rel_p = 0;
        struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_p);
        if (m)
        {
            const char *use_rel = rel_p ? rel_p : "/";
            if (m->ops_ && m->ops_->canon_path_ && use_rel[0] != '\0' && !(use_rel[0] == '/' && use_rel[1] == '\0'))
            {
                if (m->ops_->canon_path_(m, use_rel, rel_canon, VFS_PATH_MAX) == 0)
                    use_rel = rel_canon;
            }
            if (m->mount_point_[0] == '/' && m->mount_point_[1] == '\0')
            {
                strncpy(final_cwd, use_rel, (usize)(VFS_PATH_MAX - 1));
                final_cwd[VFS_PATH_MAX - 1] = '\0';
            }
            else if (use_rel[0] == '\0' || (use_rel[0] == '/' && use_rel[1] == '\0'))
            {
                strncpy(final_cwd, m->mount_point_, (usize)(VFS_PATH_MAX - 1));
                final_cwd[VFS_PATH_MAX - 1] = '\0';
            }
            else
            {
                usize mplen = strlen(m->mount_point_);
                usize rlen = strlen(use_rel);
                if (mplen + rlen < (usize)VFS_PATH_MAX)
                {
                    memcpy(final_cwd, m->mount_point_, mplen);
                    memcpy(final_cwd + mplen, use_rel, rlen + 1);
                }
            }
            vfs__mount_dec_ref(m);
        }
    }
    int i = 0;
    while (final_cwd[i] && i < VFS_PATH_MAX - 1)
    {
        cwd[i] = final_cwd[i];
        i++;
    }
    cwd[i] = '\0';
out:
    vfs__path_free(rel_canon);
    vfs__path_free(final_cwd);
    vfs__path_free(safe_path);
    return rc;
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
            out_buf[out_idx++] = '/';
    }
    else
    {
        int in_idx = 0;
        if (rel[0] != '/' && out_idx < buf_sz - 1)
            out_buf[out_idx++] = '/';
        while (rel[in_idx] && out_idx < buf_sz - 1)
            out_buf[out_idx++] = rel[in_idx++];
    }
    out_buf[out_idx] = '\0';
}
int vfs__mkdir_mode(const char *path, u32 mode)
{
    if (!path)
        return -err_inval;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon(path, false, safe_path, VFS_PATH_MAX);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    if (!is_vfs_path_valid(safe_path))
    {
        vfs__path_free(safe_path);
        return -err_inval;
    }
    struct stat existing;
    if (vfs__stat_abs(safe_path, &existing) == 0)
    {
        vfs__path_free(safe_path);
        return -err_exist;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
    {
        vfs__path_free(safe_path);
        return -err_noent;
    }
    if ((m->flags_ & MNT_RDONLY) || !m->ops_ || (!m->ops_->mkdir_ && !m->ops_->mkdir_mode_))
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return -err_rofs;
    }
    int werr = vfs__check_dac_write(safe_path);
    if (werr != 0)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return werr;
    }
    int res = m->ops_->mkdir_mode_ ? m->ops_->mkdir_mode_(m, rel_path, mode) : m->ops_->mkdir_(m, rel_path);
    vfs__mount_dec_ref(m);
    vfs__path_free(safe_path);
    return res;
}
int vfs__mkdir(const char *path)
{
    return vfs__mkdir_mode(path, 0777U);
}
static int vfs__unlink_inner(const char *path, bool is_rmdir)
{
    if (!path)
        return -err_inval;
    if (path[0] == '\0')
        return -err_noent;
    int dot = check_dot_leaf(path);
    if (dot != 0)
    {
        if (is_rmdir)
            return (dot == 1) ? -err_inval : -err_notempty;
        return -err_isdir;
    }
    bool is_need_dir = false;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(path, false, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    struct stat st;
    int sres = is_need_dir ? vfs__stat_abs(safe_path, &st) : vfs__lstat_abs(safe_path, &st);
    if (sres != 0)
    {
        vfs__path_free(safe_path);
        return sres;
    }
    if ((is_need_dir && !st.is_dir_) || (is_rmdir && !st.is_dir_))
    {
        vfs__path_free(safe_path);
        return -err_notdir;
    }
    if (!is_rmdir && st.is_dir_)
    {
        vfs__path_free(safe_path);
        return -err_isdir;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
    {
        vfs__path_free(safe_path);
        return -err_noent;
    }
    if (!rel_path || rel_path[0] == '\0' || (rel_path[0] == '/' && rel_path[1] == '\0') || has_vfs_nested_mount(safe_path))
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return -err_busy;
    }
    if ((m->flags_ & MNT_RDONLY) || !m->ops_ || !m->ops_->unlink_)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return -err_rofs;
    }
    int werr = vfs__check_dac_write(safe_path);
    if (werr != 0)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return werr;
    }
    int res = m->ops_->unlink_(m, rel_path);
    vfs__mount_dec_ref(m);
    if (res == 0)
    {
        elf__exec_cache_inval_path(safe_path);
        elf__dyn_cache_inval_path(safe_path);
    }
    vfs__path_free(safe_path);
    return res;
}
int vfs__rmdir(const char *path)
{
    return vfs__unlink_inner(path, true);
}
int vfs__unlink(const char *path)
{
    return vfs__unlink_inner(path, false);
}
int vfs__rename(const char *old_path, const char *new_path)
{
    if (!old_path || !new_path)
        return -err_inval;
    if (old_path[0] == '\0' || new_path[0] == '\0')
        return -err_noent;
    if (check_dot_leaf(old_path) != 0 || check_dot_leaf(new_path) != 0)
        return -err_busy;
    bool is_old_need_dir = false;
    bool is_new_need_dir = false;
    char *safe_old = vfs__path_alloc();
    char *safe_new = vfs__path_alloc();
    if (!safe_old || !safe_new)
    {
        vfs__path_free(safe_old);
        vfs__path_free(safe_new);
        return -err_nomem;
    }
    int res = 0;
    int c1 = vfs__resolve_canon_ex(old_path, false, safe_old, VFS_PATH_MAX, &is_old_need_dir);
    if (c1 != 0)
    {
        res = c1;
        goto out;
    }
    int c2 = vfs__resolve_canon_ex(new_path, false, safe_new, VFS_PATH_MAX, &is_new_need_dir);
    if (c2 != 0)
    {
        res = c2;
        goto out;
    }
    if (!is_vfs_path_valid(safe_new))
    {
        res = -err_inval;
        goto out;
    }
    if (is_old_need_dir || is_new_need_dir)
    {
        struct stat ost;
        int os = is_old_need_dir ? vfs__stat_abs(safe_old, &ost) : vfs__lstat_abs(safe_old, &ost);
        if (os != 0)
        {
            res = os;
            goto out;
        }
        if (!ost.is_dir_)
        {
            res = -err_notdir;
            goto out;
        }
        if (is_new_need_dir)
        {
            struct stat nst;
            if (vfs__stat_abs(safe_new, &nst) == 0 && !nst.is_dir_)
            {
                res = -err_notdir;
                goto out;
            }
        }
    }
    const char *rel_old = 0;
    const char *rel_new = 0;
    struct vfs_mount *m1 = vfs__resolve_mount_ref(safe_old, &rel_old);
    struct vfs_mount *m2 = vfs__resolve_mount_ref(safe_new, &rel_new);
    if (!m1 || !m2)
    {
        if (m1)
            vfs__mount_dec_ref(m1);
        if (m2)
            vfs__mount_dec_ref(m2);
        res = -err_noent;
        goto out;
    }
    if (m1 != m2)
    {
        vfs__mount_dec_ref(m1);
        vfs__mount_dec_ref(m2);
        res = -err_xdev;
        goto out;
    }
    vfs__mount_dec_ref(m2);
    if (!rel_old || rel_old[0] == '\0' || (rel_old[0] == '/' && rel_old[1] == '\0') || has_vfs_nested_mount(safe_old) || !rel_new || rel_new[0] == '\0' || (rel_new[0] == '/' && rel_new[1] == '\0') || has_vfs_nested_mount(safe_new))
    {
        vfs__mount_dec_ref(m1);
        res = -err_busy;
        goto out;
    }
    if ((m1->flags_ & MNT_RDONLY) || !m1->ops_ || !m1->ops_->rename_)
    {
        vfs__mount_dec_ref(m1);
        res = -err_rofs;
        goto out;
    }
    if (vfs__check_dac_write(safe_old) != 0 || vfs__check_dac_write(safe_new) != 0)
    {
        vfs__mount_dec_ref(m1);
        res = -err_acces;
        goto out;
    }
    res = m1->ops_->rename_(m1, rel_old, rel_new);
    vfs__mount_dec_ref(m1);
    if (res == 0)
    {
        elf__exec_cache_inval_path(safe_old);
        elf__exec_cache_inval_path(safe_new);
        elf__dyn_cache_inval_path(safe_old);
        elf__dyn_cache_inval_path(safe_new);
    }
out:
    vfs__path_free(safe_new);
    vfs__path_free(safe_old);
    return res;
}
int vfs__stat_abs(const char *safe_path, struct stat *out_st)
{
    if (!safe_path || !out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_ || !m->ops_->stat_)
    {
        vfs__mount_dec_ref(m);
        return -err_nosys;
    }
    int res = m->ops_->stat_(m, rel_path, out_st);
    if (res == 0)
    {
        out_st->st_dev_ = m->mount_id_ ? m->mount_id_ : 1U;
        if (out_st->st_nlink_ == 0)
            out_st->st_nlink_ = out_st->is_dir_ ? 2U : 1U;
    }
    vfs__mount_dec_ref(m);
    return res;
}
int vfs__stat(const char *path, struct stat *out_st)
{
    if (!out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    bool is_need_dir = false;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(path, true, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    int sres = vfs__stat_abs(safe_path, out_st);
    vfs__path_free(safe_path);
    if (sres == 0 && is_need_dir && !out_st->is_dir_)
        return -err_notdir;
    return sres;
}
int vfs__lstat_abs(const char *safe_path, struct stat *out_st)
{
    if (!safe_path || !out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if (!m->ops_)
    {
        vfs__mount_dec_ref(m);
        return -err_nosys;
    }
    int res = m->ops_->lstat_ ? m->ops_->lstat_(m, rel_path, out_st) : (m->ops_->stat_ ? m->ops_->stat_(m, rel_path, out_st) : -err_nosys);
    if (res == 0)
    {
        out_st->st_dev_ = m->mount_id_ ? m->mount_id_ : 1U;
        if (out_st->st_nlink_ == 0)
            out_st->st_nlink_ = out_st->is_dir_ ? 2U : 1U;
    }
    vfs__mount_dec_ref(m);
    return res;
}
int vfs__lstat(const char *path, struct stat *out_st)
{
    if (!out_st)
        return -err_inval;
    memset(out_st, 0, sizeof(struct stat));
    bool is_need_dir = false;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(path, false, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    int sres = is_need_dir ? vfs__stat_abs(safe_path, out_st) : vfs__lstat_abs(safe_path, out_st);
    vfs__path_free(safe_path);
    if (sres == 0 && is_need_dir && !out_st->is_dir_)
        return -err_notdir;
    return sres;
}
int vfs__link(const char *old_path, const char *new_path)
{
    if (!old_path || !new_path)
        return -err_inval;
    char *safe_old = vfs__path_alloc();
    char *safe_new = vfs__path_alloc();
    if (!safe_old || !safe_new)
    {
        vfs__path_free(safe_old);
        vfs__path_free(safe_new);
        return -err_nomem;
    }
    int res = 0;
    int c1 = vfs__resolve_canon(old_path, false, safe_old, VFS_PATH_MAX);
    if (c1 != 0)
    {
        res = c1;
        goto out;
    }
    int c2 = vfs__resolve_canon(new_path, false, safe_new, VFS_PATH_MAX);
    if (c2 != 0)
    {
        res = c2;
        goto out;
    }
    if (!is_vfs_path_valid(safe_new))
    {
        res = -err_inval;
        goto out;
    }
    const char *rel_old = 0;
    const char *rel_new = 0;
    struct vfs_mount *m1 = vfs__resolve_mount_ref(safe_old, &rel_old);
    struct vfs_mount *m2 = vfs__resolve_mount_ref(safe_new, &rel_new);
    if (!m1 || !m2)
    {
        if (m1)
            vfs__mount_dec_ref(m1);
        if (m2)
            vfs__mount_dec_ref(m2);
        res = -err_noent;
        goto out;
    }
    if (m1 != m2)
    {
        vfs__mount_dec_ref(m1);
        vfs__mount_dec_ref(m2);
        res = -err_xdev;
        goto out;
    }
    vfs__mount_dec_ref(m2);
    if ((m1->flags_ & MNT_RDONLY) || !m1->ops_ || !m1->ops_->link_)
    {
        vfs__mount_dec_ref(m1);
        res = -err_rofs;
        goto out;
    }
    if (vfs__check_dac_read(safe_old) != 0 || vfs__check_dac_write(safe_new) != 0)
    {
        vfs__mount_dec_ref(m1);
        res = -err_acces;
        goto out;
    }
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
    {
        struct stat ost;
        int sr = vfs__lstat_abs(safe_old, &ost);
        if (sr != 0)
        {
            vfs__mount_dec_ref(m1);
            res = sr;
            goto out;
        }
        if (ost.uid_ != (u32)cur_task->euid_)
        {
            if ((ost.mode_ & 0170000U) != 0100000U || (ost.mode_ & 06000U) != 0 || vfs__access_abs(safe_old, 6) != 0)
            {
                vfs__mount_dec_ref(m1);
                res = -err_perm;
                goto out;
            }
        }
    }
    res = m1->ops_->link_(m1, rel_old, rel_new);
    vfs__mount_dec_ref(m1);
out:
    vfs__path_free(safe_new);
    vfs__path_free(safe_old);
    return res;
}
int vfs__symlink(const char *target, const char *link_path)
{
    if (!target || !link_path)
        return -err_inval;
    if (target[0] == '\0' || link_path[0] == '\0')
        return -err_noent;
    bool is_need_dir = false;
    char *safe_link = vfs__path_alloc();
    if (!safe_link)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(link_path, false, safe_link, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_link);
        return cres;
    }
    if (is_need_dir)
    {
        struct stat st;
        int rc = (vfs__lstat_abs(safe_link, &st) == 0) ? -err_exist : -err_noent;
        vfs__path_free(safe_link);
        return rc;
    }
    if (!is_vfs_path_valid(safe_link))
    {
        vfs__path_free(safe_link);
        return -err_inval;
    }
    const char *rel_link = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_link, &rel_link);
    if (!m)
    {
        vfs__path_free(safe_link);
        return -err_noent;
    }
    if ((m->flags_ & MNT_RDONLY) || !m->ops_ || !m->ops_->symlink_)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_link);
        return -err_rofs;
    }
    if (vfs__check_dac_write(safe_link) != 0)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_link);
        return -err_acces;
    }
    int res = m->ops_->symlink_(m, target, rel_link);
    vfs__mount_dec_ref(m);
    vfs__path_free(safe_link);
    return res;
}
int vfs__readlink(const char *path, char *out_buf, int max_len)
{
    if (!path || !out_buf || max_len <= 0)
        return -err_inval;
    bool is_need_dir = false;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(path, false, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    if (is_need_dir)
    {
        struct stat st;
        int sr = vfs__stat_abs(safe_path, &st);
        vfs__path_free(safe_path);
        if (sr != 0)
            return sr;
        return st.is_dir_ ? -err_inval : -err_notdir;
    }
    if (vfs__check_dac_read(safe_path) != 0)
    {
        vfs__path_free(safe_path);
        return -err_acces;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
    {
        vfs__path_free(safe_path);
        return -err_noent;
    }
    if (!m->ops_ || !m->ops_->readlink_)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return -err_inval;
    }
    int res = m->ops_->readlink_(m, rel_path, out_buf, max_len);
    vfs__mount_dec_ref(m);
    vfs__path_free(safe_path);
    return res;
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
        if (fd >= 0 && fd <= 2 && !is_vfs_redirected(fd))
        {
            out_st->mode_ = 0020620;
            out_st->st_dev_ = 1;
            out_st->st_ino_ = (u32)(fd + 1);
            out_st->st_nlink_ = 1U;
            return 0;
        }
        return -err_badf;
    }
    int rc = vfs__node_stat(node, out_st);
    vfs__rel_node(node);
    return rc;
}
void vfs__sync(void)
{
    vfs__sync_fs_mounts();
    bcache__flush();
    vfs__flush_block_mounts();
}
static int vfs__chmod_abs(const char *safe_path, u32 mode)
{
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if ((m->flags_ & MNT_RDONLY) || !m->ops_ || !m->ops_->chmod_)
    {
        vfs__mount_dec_ref(m);
        return -err_rofs;
    }
    int werr = vfs__check_dac_write(safe_path);
    if (werr != 0)
    {
        vfs__mount_dec_ref(m);
        return werr;
    }
    int res = m->ops_->chmod_(m, rel_path, mode);
    vfs__mount_dec_ref(m);
    return res;
}
int vfs__chmod(const char *path, u32 mode)
{
    if (!path)
        return -err_inval;
    bool is_need_dir = false;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(path, true, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    if (is_need_dir)
    {
        struct stat st;
        int sr = vfs__stat_abs(safe_path, &st);
        if (sr != 0)
        {
            vfs__path_free(safe_path);
            return sr;
        }
        if (!st.is_dir_)
        {
            vfs__path_free(safe_path);
            return -err_notdir;
        }
    }
    int res = vfs__chmod_abs(safe_path, mode);
    vfs__path_free(safe_path);
    return res;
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
    if (node->mount_ && (node->mount_->flags_ & MNT_RDONLY))
    {
        vfs__rel_node(node);
        return -err_rofs;
    }
    if (node->fchmod_)
    {
        int res = node->fchmod_(node, mode);
        vfs__rel_node(node);
        return res;
    }
    vfs__rel_node(node);
    return -err_opnotsupp;
}
static int vfs__chown_abs(const char *safe_path, u32 uid, u32 gid)
{
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
        return -err_noent;
    if ((m->flags_ & MNT_RDONLY) || !m->ops_ || !m->ops_->chown_)
    {
        vfs__mount_dec_ref(m);
        return -err_rofs;
    }
    int werr = vfs__check_dac_write(safe_path);
    if (werr != 0)
    {
        vfs__mount_dec_ref(m);
        return werr;
    }
    int res = m->ops_->chown_(m, rel_path, uid, gid);
    vfs__mount_dec_ref(m);
    return res;
}
int vfs__chown(const char *path, u32 uid, u32 gid)
{
    if (!path)
        return -err_inval;
    bool is_need_dir = false;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(path, true, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    if (is_need_dir)
    {
        struct stat st;
        int sr = vfs__stat_abs(safe_path, &st);
        if (sr != 0)
        {
            vfs__path_free(safe_path);
            return sr;
        }
        if (!st.is_dir_)
        {
            vfs__path_free(safe_path);
            return -err_notdir;
        }
    }
    int res = vfs__chown_abs(safe_path, uid, gid);
    vfs__path_free(safe_path);
    return res;
}
int vfs__lchown(const char *path, u32 uid, u32 gid)
{
    if (!path)
        return -err_inval;
    bool is_need_dir = false;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(path, false, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    struct stat st;
    int lres = vfs__lstat_abs(safe_path, &st);
    if (lres != 0)
    {
        vfs__path_free(safe_path);
        return lres;
    }
    if (is_need_dir && !st.is_dir_)
    {
        vfs__path_free(safe_path);
        return -err_notdir;
    }
    // NEVER ever ever follow a symlink target on lchown
    if ((st.mode_ & 0170000U) == 0120000U)
    {
        vfs__path_free(safe_path);
        if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
            return -err_perm;
        return 0;
    }
    int res = vfs__chown_abs(safe_path, uid, gid);
    vfs__path_free(safe_path);
    return res;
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
    if (node->mount_ && (node->mount_->flags_ & MNT_RDONLY))
    {
        vfs__rel_node(node);
        return -err_rofs;
    }
    if (node->fchown_)
    {
        int res = node->fchown_(node, uid, gid);
        vfs__rel_node(node);
        return res;
    }
    vfs__rel_node(node);
    return -err_opnotsupp;
}
int vfs__getflags(const char *path, u32 *out_flags)
{
    if (!path || !out_flags)
        return -err_inval;
    *out_flags = 0;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon(path, true, safe_path, VFS_PATH_MAX);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
    {
        vfs__path_free(safe_path);
        return -err_noent;
    }
    if (!m->ops_ || !m->ops_->get_flags_)
    {
        vfs__mount_dec_ref(m);
        struct stat st;
        int sr = vfs__stat_abs(safe_path, &st);
        vfs__path_free(safe_path);
        return sr;
    }
    int res = m->ops_->get_flags_(m, rel_path, out_flags);
    vfs__mount_dec_ref(m);
    vfs__path_free(safe_path);
    return res;
}
int vfs__setflags(const char *path, u32 flags)
{
    if (!path)
        return -err_inval;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon(path, true, safe_path, VFS_PATH_MAX);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    int werr = vfs__check_dac_write(safe_path);
    if (werr != 0)
    {
        vfs__path_free(safe_path);
        return werr;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
    {
        vfs__path_free(safe_path);
        return -err_noent;
    }
    if ((m->flags_ & MNT_RDONLY) || !m->ops_ || !m->ops_->set_flags_)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return -err_rofs;
    }
    int res = m->ops_->set_flags_(m, rel_path, flags);
    vfs__mount_dec_ref(m);
    vfs__path_free(safe_path);
    return res;
}
int vfs__utime_ex(const char *path, u32 atime, u32 mtime, bool is_follow)
{
    if (!path)
        return -err_inval;
    bool is_need_dir = false;
    char *safe_path = vfs__path_alloc();
    if (!safe_path)
        return -err_nomem;
    int cres = vfs__resolve_canon_ex(path, is_follow, safe_path, VFS_PATH_MAX, &is_need_dir);
    if (cres != 0)
    {
        vfs__path_free(safe_path);
        return cres;
    }
    if (is_need_dir)
    {
        struct stat st;
        int sr = is_follow ? vfs__stat_abs(safe_path, &st) : vfs__lstat_abs(safe_path, &st);
        if (sr != 0)
        {
            vfs__path_free(safe_path);
            return sr;
        }
        if (!st.is_dir_)
        {
            vfs__path_free(safe_path);
            return -err_notdir;
        }
    }
    int werr = vfs__check_dac_write(safe_path);
    if (werr != 0)
    {
        vfs__path_free(safe_path);
        return werr;
    }
    const char *rel_path = 0;
    struct vfs_mount *m = vfs__resolve_mount_ref(safe_path, &rel_path);
    if (!m)
    {
        vfs__path_free(safe_path);
        return -err_noent;
    }
    if ((m->flags_ & MNT_RDONLY) || !m->ops_ || !m->ops_->utime_)
    {
        vfs__mount_dec_ref(m);
        vfs__path_free(safe_path);
        return -err_rofs;
    }
    int res = m->ops_->utime_(m, rel_path, atime, mtime, is_follow);
    vfs__mount_dec_ref(m);
    vfs__path_free(safe_path);
    return res;
}
int vfs__utime(const char *path, u32 atime, u32 mtime)
{
    return vfs__utime_ex(path, atime, mtime, true);
}

// end