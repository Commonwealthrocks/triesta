// tin_fs.c
// last updated: 21/12/2026
#include "tin/tin_obj.h"
#include "core/lock.h"
#include "core/task.h"
#include "dlib/string.h"
#include "drivers/keyboard.h"
#include "drivers/pty.h"
#include "drivers/terminal.h"
#include "fs/path_handler.h"
#include "fs/pipe.h"
#include "fs/vfs/vfs_internal.h"
#include "exec/elf.h"
#include "mm/heap.h"
#include "mm/page_cache.h"
#include "posix/errno.h"
#include "posix/termios.h"
#include "security/sandbox.h"
#include "syscalls/uaccess.h"
extern void posix__hash_cache_inval_ino(u32 dev, u32 ino);
struct tin_vfs_obj
{
    struct tin_kobj base_;
    char root_path_[TIN_ABI_PATH_MAX];
    struct vfs_node *node_;
    struct vfs_mount *pin_mnt_;
    u32 pin_mnt_id_;
    u32 pin_dev_;
    u32 pin_ino_;
    smp_spinlock_t lock__;
    u64 pos_;
    bool is_lstat_;
};
static void tin_vfs__destroy(struct tin_kobj *obj)
{
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    if (!v)
        return;
    if (v->node_)
    {
        vfs__rel_node(v->node_);
        v->node_ = 0;
    }
    mfree_kern(v);
}
static bool tin_vfs__is_ready(struct tin_kobj *obj, u64 *out_next_tick)
{
    (void)out_next_tick;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    if (!v)
        return false;
    if (v->base_.kind_ == _tin_kind_con)
    {
        if (v->node_ && v->node_->is_pty_)
            return pty__poll_events(v->node_, 0x0001) != 0;
        if (!v->node_)
            return has_kbd_char();
        if (v->node_->read_ == 0)
            return true;
        return has_pipe_data(v->node_) || has_kbd_char();
    }
    if (v->node_)
    {
        if (v->node_->is_pty_)
            return pty__poll_events(v->node_, 0x0001) != 0;
        if (v->node_->read_ && !v->node_->write_ && v->node_->mode_ == 0010600)
            return has_pipe_data(v->node_);
        if (v->node_->write_ && !v->node_->read_ && v->node_->mode_ == 0010600)
            return can_pipe_write(v->node_);
    }
    return true;
}
static const struct tin_kobj_ops tin_vfs_ops__ = {
    .destroy_ = tin_vfs__destroy,
    .is_ready_ = tin_vfs__is_ready};
int tin_vfs__wrap_node(struct hnd_table *tbl, struct vfs_node *node, u32 kind, const char *root_path, struct vfs_mount *pin_mnt, tin_rights rights, u32 flags, tin_handle *out_h)
{
    if (!tbl || !out_h)
        return -err_inval;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)malloc_kern(sizeof(*v));
    if (!v)
        return -err_nomem;
    memset(v, 0, sizeof(*v));
    v->base_.kind_ = kind;
    v->base_.refcount_ = 1;
    v->base_.ops_ = &tin_vfs_ops__;
    v->lock__ = SMP_SPINLOCK_INIT;
    v->node_ = node;
    if (node)
        __sync_add_and_fetch(&node->refcount_, 1);
    if (root_path)
    {
        strncpy(v->root_path_, root_path, TIN_ABI_PATH_MAX - 1);
        v->root_path_[TIN_ABI_PATH_MAX - 1] = '\0';
    }
    v->pin_mnt_ = pin_mnt;
    v->pin_mnt_id_ = pin_mnt ? pin_mnt->mount_id_ : 0;
    if (kind == _tin_kind_dir && root_path && root_path[0])
    {
        struct stat pst;
        if (vfs__lstat(root_path, &pst) == 0)
        {
            v->pin_dev_ = pst.st_dev_;
            v->pin_ino_ = pst.st_ino_;
        }
    }
    int rc = hnd__alloc(tbl, &v->base_, rights, flags, out_h);
    tin_kobj__unref(&v->base_);
    return rc;
}
int tin_con__wrap_node(struct hnd_table *tbl, struct vfs_node *node, tin_rights rights, u32 flags, tin_handle *out_h)
{
    return tin_vfs__wrap_node(tbl, node, _tin_kind_con, "", 0, rights, flags, out_h);
}
struct vfs_node *tin_vfs__fetch_exe_node(struct tin_kobj *obj, char *out_label, usize cap)
{
    if (!obj || obj->kind_ != _tin_kind_file)
        return 0;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    if (out_label && cap > 0)
    {
        strncpy(out_label, v->root_path_, cap - 1);
        out_label[cap - 1] = '\0';
    }
    return v->node_;
}
struct vfs_node *tin_vfs__borrow_node(struct tin_kobj *obj)
{
    if (!obj || (obj->kind_ != _tin_kind_file && obj->kind_ != _tin_kind_con))
        return 0;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    return v->node_;
}
static int copy_user_rel_path(const char *user_ptr, usize len, bool allow_empty, char *out_buf, usize cap)
{
    if (len >= cap)
        return -err_nametoolong;
    if (len == 0)
    {
        if (!allow_empty)
            return -err_inval;
        out_buf[0] = '\0';
        return 0;
    }
    if (!user_ptr)
        return -err_fault;
    if (uaccess__from_user(out_buf, user_ptr, len) != 0)
        return -err_fault;
    for (usize i = 0; i < len; i++)
    {
        if (out_buf[i] == '\0')
            return -err_inval;
    }
    out_buf[len] = '\0';
    return 0;
}
static int count_depth_under(const char *full, const char *base, int *out_depth)
{
    int d = 0;
    if (strcmp(base, "/") != 0)
    {
        usize blen = strlen(base);
        if (vfs__strncasecmp(full, base, blen) != 0)
            return -err_acces;
        if (full[blen] != '\0' && full[blen] != '/')
            return -err_acces;
        const char *p = full + blen;
        while (*p)
        {
            while (*p == '/')
                p++;
            if (!*p)
                break;
            d++;
            while (*p && *p != '/')
                p++;
        }
    }
    else
    {
        const char *p = full;
        while (*p)
        {
            while (*p == '/')
                p++;
            if (!*p)
                break;
            d++;
            while (*p && *p != '/')
                p++;
        }
    }
    *out_depth = d;
    return 0;
}
static void pop_path_component(char *path, const char *base)
{
    usize len = strlen(path);
    usize blen = strlen(base);
    if (len <= blen)
        return;
    while (len > blen && path[len - 1] == '/')
        len--;
    while (len > blen && path[len - 1] != '/')
        len--;
    if (len > 1 && path[len - 1] == '/')
        len--;
    if (len < blen)
        len = blen;
    path[len] = '\0';
}
static int check_mount_boundary(const struct tin_vfs_obj *dir, tin_rights dir_rights, const char *path)
{
    const char *rel = 0;
    struct vfs_mount *m = vfs__resolve_mount(path, &rel);
    if (!m)
        return -err_noent;
    if (dir->pin_mnt_)
    {
        if (!is_vfs_mount_alive(dir->pin_mnt_, dir->pin_mnt_id_))
            return -err_noent;
        if (m != dir->pin_mnt_ && !(dir_rights & TIN_RIGHT_CROSS_MOUNT))
            return -err_xdev;
    }
    return 0;
}
static int check_dir_root_pinned(const struct tin_vfs_obj *dir)
{
    if (!dir || !dir->root_path_[0])
        return -err_badf;
    if (strcmp(dir->root_path_, "/") == 0)
        return 0;
    char prefix[TIN_ABI_PATH_MAX];
    const char *p = dir->root_path_;
    usize plen = 0;
    if (*p == '/')
        prefix[plen++] = *p++;
    struct stat st;
    memset(&st, 0, sizeof(st));
    while (*p)
    {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        if (plen > 1 && plen + 1 < sizeof(prefix))
            prefix[plen++] = '/';
        while (*p && *p != '/')
        {
            if (plen + 1 >= sizeof(prefix))
                return -err_nametoolong;
            prefix[plen++] = *p++;
        }
        prefix[plen] = '\0';
        if (vfs__lstat(prefix, &st) != 0)
            return -err_noent;
        if ((st.mode_ & 0170000U) == 0120000U)
            return -err_acces;
    }
    if ((st.mode_ & 0170000U) != 0040000U)
        return -err_notdir;
    if (dir->pin_ino_ != 0 && (st.st_dev_ != dir->pin_dev_ || st.st_ino_ != dir->pin_ino_))
        return -err_noent;
    return 0;
}
static int tin_vfs__resolve_beneath(const struct tin_vfs_obj *dir, tin_rights dir_rights, const char *rel_in, bool follow_last, bool allow_empty, char *out_path, usize cap)
{
    if (!dir || dir->base_.kind_ != _tin_kind_dir || !dir->root_path_[0])
        return -err_badf;
    int pin_rc = check_dir_root_pinned(dir);
    if (pin_rc != 0)
        return pin_rc;
    const char *base = dir->root_path_;
    bool base_is_root = (strcmp(base, "/") == 0);
    if (!rel_in || rel_in[0] == '\0')
    {
        if (!allow_empty)
            return -err_inval;
        strncpy(out_path, base, cap - 1);
        out_path[cap - 1] = '\0';
        return 0;
    }
    for (const char *bp = rel_in; *bp; bp++)
    {
        if (*bp == '\\')
            return -err_acces;
    }
    if ((rel_in[0] == '/' || path__parse_drive_prefix(rel_in, 0, 0, 0, 0, 0)) && !base_is_root)
        return -err_acces;
    char rem[TIN_ABI_PATH_MAX];
    strncpy(rem, rel_in, sizeof(rem) - 1);
    rem[sizeof(rem) - 1] = '\0';
    char cur[TIN_ABI_PATH_MAX];
    strncpy(cur, base, sizeof(cur) - 1);
    cur[sizeof(cur) - 1] = '\0';
    int depth = 0;
    int symlinks = 0;
    const char *p = rem;
    if (*p == '/' && base_is_root)
    {
        while (*p == '/')
            p++;
    }
    while (*p)
    {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        char tok[64];
        usize tlen = 0;
        while (*p && *p != '/')
        {
            if (tlen >= sizeof(tok) - 1)
                return -err_nametoolong;
            tok[tlen++] = *p++;
        }
        tok[tlen] = '\0';
        while (*p == '/')
            p++;
        bool is_last = (*p == '\0');
        if (strcmp(tok, ".") == 0)
            continue;
        if (strcmp(tok, "..") == 0)
        {
            if (depth <= 0)
                return -err_acces;
            pop_path_component(cur, base);
            depth--;
            int mrc = check_mount_boundary(dir, dir_rights, cur);
            if (mrc != 0)
                return mrc;
            continue;
        }
        usize clen = strlen(cur);
        bool need_slash = !(clen == 1 && cur[0] == '/');
        if (clen + (need_slash ? 1U : 0U) + tlen >= sizeof(cur))
            return -err_nametoolong;
        if (need_slash)
            strcat(cur, "/");
        strcat(cur, tok);
        depth++;
        int mrc = check_mount_boundary(dir, dir_rights, cur);
        if (mrc != 0)
            return mrc;
        if (!is_last || follow_last)
        {
            struct stat st;
            if (vfs__lstat(cur, &st) == 0 && (st.mode_ & 0170000U) == 0120000U)
            {
                symlinks++;
                if (symlinks > 8)
                    return -err_loop;
                char target[TIN_ABI_PATH_MAX];
                int rlen = vfs__readlink(cur, target, (int)sizeof(target) - 1);
                if (rlen <= 0)
                    return (rlen < 0) ? rlen : -err_io;
                target[rlen] = '\0';
                char combined[TIN_ABI_PATH_MAX];
                if (target[0] == '/')
                {
                    if (!base_is_root)
                    {
                        int nd = 0;
                        if (count_depth_under(target, base, &nd) != 0)
                            return -err_acces;
                    }
                    strncpy(cur, base, sizeof(cur) - 1);
                    cur[sizeof(cur) - 1] = '\0';
                    depth = 0;
                    const char *t_rel = target;
                    if (!base_is_root)
                        t_rel += strlen(base);
                    while (*t_rel == '/')
                        t_rel++;
                    if (is_last)
                    {
                        strncpy(combined, t_rel, sizeof(combined) - 1);
                        combined[sizeof(combined) - 1] = '\0';
                    }
                    else
                    {
                        if (strlen(t_rel) + 1 + strlen(p) >= sizeof(combined))
                            return -err_nametoolong;
                        strcpy(combined, t_rel);
                        if (combined[0])
                            strcat(combined, "/");
                        strcat(combined, p);
                    }
                }
                else
                {
                    pop_path_component(cur, base);
                    depth--;
                    if (is_last)
                    {
                        strncpy(combined, target, sizeof(combined) - 1);
                        combined[sizeof(combined) - 1] = '\0';
                    }
                    else
                    {
                        if (strlen(target) + 1 + strlen(p) >= sizeof(combined))
                            return -err_nametoolong;
                        strcpy(combined, target);
                        strcat(combined, "/");
                        strcat(combined, p);
                    }
                }
                strncpy(rem, combined, sizeof(rem) - 1);
                rem[sizeof(rem) - 1] = '\0';
                p = rem;
                if (*p == '\0')
                    break;
            }
        }
    }
    char norm_cur[TIN_ABI_PATH_MAX];
    path__norm_full(cur, "/", norm_cur, (int)sizeof(norm_cur));
    if (!base_is_root)
    {
        int nd = 0;
        if (count_depth_under(norm_cur, base, &nd) != 0)
            return -err_acces;
    }
    int fmc = check_mount_boundary(dir, dir_rights, norm_cur);
    if (fmc != 0)
        return fmc;
    strncpy(out_path, norm_cur, cap - 1);
    out_path[cap - 1] = '\0';
    return 0;
}
static int check_open_flags_pledge(u32 flags)
{
    if (!cur_task || !cur_task->is_ring3_ || !cur_task->is_pledge_active_)
        return 0;
    u32 req = PLEDGE_STDIO;
    if ((flags & (TIN_ABI_OPEN_READ | TIN_ABI_OPEN_STAT_ONLY | TIN_ABI_OPEN_DIR)) || !(flags & TIN_ABI_OPEN_WRITE))
        req |= PLEDGE_RPATH;
    if (flags & (TIN_ABI_OPEN_WRITE | TIN_ABI_OPEN_TRUNC | TIN_ABI_OPEN_APPEND))
        req |= PLEDGE_WPATH;
    if (flags & TIN_ABI_OPEN_CREAT)
        req |= PLEDGE_CPATH;
    if ((cur_task->pledge_flags_ & req) != req)
    {
        task__send_sig(cur_task, 9);
        return -err_perm;
    }
    return 0;
}
u64 sys_tin__fs_open(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_fs_open_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((req.flags_ & ~(TIN_ABI_OPEN_ALL | TIN_ABI_FLAG_NONBLOCK)) != 0 ||
        (req.rights_ & ~TIN_RIGHT_ALL_VALID) != 0)
        return (u64)-err_inval;
    if (!req.out_h_)
        return (u64)-err_fault;
    rc = check_open_flags_pledge(req.flags_);
    if (rc != 0)
        return (u64)rc;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    struct tin_kobj *dobj = 0;
    tin_rights dir_rights = 0;
    rc = hnd__get(tbl, req.dir_, _tin_kind_dir, TIN_RIGHT_LOOKUP, &dobj, &dir_rights, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_vfs_obj *dir = (struct tin_vfs_obj *)dobj;
    if (req.flags_ & TIN_ABI_OPEN_CREAT)
    {
        if ((dir_rights & TIN_RIGHT_CREATE) == 0)
        {
            tin_kobj__unref(dobj);
            return (u64)-err_perm;
        }
    }
    if ((req.flags_ & TIN_ABI_OPEN_READ) && !(dir_rights & TIN_RIGHT_READ))
    {
        tin_kobj__unref(dobj);
        return (u64)-err_perm;
    }
    if ((req.flags_ & (TIN_ABI_OPEN_WRITE | TIN_ABI_OPEN_TRUNC | TIN_ABI_OPEN_APPEND)) && !(dir_rights & TIN_RIGHT_WRITE))
    {
        tin_kobj__unref(dobj);
        return (u64)-err_perm;
    }
    char rel_buf[TIN_ABI_PATH_MAX];
    rc = copy_user_rel_path(req.path_, req.path_len_, true, rel_buf, sizeof(rel_buf));
    if (rc != 0)
    {
        tin_kobj__unref(dobj);
        return (u64)rc;
    }
    bool follow = (req.flags_ & TIN_ABI_OPEN_NOFOLLOW) == 0;
    char resolved[TIN_ABI_PATH_MAX];
    rc = tin_vfs__resolve_beneath(dir, dir_rights, rel_buf, follow, true, resolved, sizeof(resolved));
    if (rc != 0)
    {
        tin_kobj__unref(dobj);
        return (u64)rc;
    }
    u32 uperms = UNVEIL_READ;
    if (req.flags_ & (TIN_ABI_OPEN_WRITE | TIN_ABI_OPEN_TRUNC | TIN_ABI_OPEN_APPEND))
        uperms |= UNVEIL_WRITE;
    if (req.flags_ & TIN_ABI_OPEN_CREAT)
        uperms |= UNVEIL_CREATE;
    if (!is_unveil_ok(cur_task, resolved, uperms))
    {
        tin_kobj__unref(dobj);
        return (u64)-err_acces;
    }
    struct stat st;
    int sres = follow ? vfs__stat(resolved, &st) : vfs__lstat(resolved, &st);
    const char *mrel = 0;
    struct vfs_mount *child_mnt = vfs__resolve_mount(resolved, &mrel);
    if (req.flags_ & TIN_ABI_OPEN_STAT_ONLY)
    {
        if (sres != 0)
        {
            tin_kobj__unref(dobj);
            return (u64)sres;
        }
        tin_rights stat_max = dir_rights & (TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER | TIN_RIGHT_CROSS_MOUNT);
        if (req.rights_ && (req.rights_ & ~stat_max) != 0)
        {
            tin_kobj__unref(dobj);
            return (u64)-err_perm;
        }
        tin_rights granted = req.rights_ ? (req.rights_ & stat_max) : (stat_max & ~TIN_RIGHT_CROSS_MOUNT);
        u32 k = st.is_dir_ ? _tin_kind_dir : _tin_kind_file;
        tin_handle out = TIN_HANDLE_INVALID;
        rc = tin_vfs__wrap_node(tbl, 0, k, resolved, child_mnt, granted, req.flags_, &out);
        tin_kobj__unref(dobj);
        if (rc == 0)
        {
            struct tin_kobj *no = 0;
            if (hnd__get(tbl, out, k, 0, &no, 0, 0) == 0)
            {
                ((struct tin_vfs_obj *)no)->is_lstat_ = !follow;
                tin_kobj__unref(no);
            }
            if (uaccess__to_user(req.out_h_, &out, sizeof(out)) != 0)
            {
                hnd__close(tbl, out);
                return (u64)-err_fault;
            }
        }
        return (u64)rc;
    }
    if ((req.flags_ & TIN_ABI_OPEN_DIR) || (sres == 0 && st.is_dir_))
    {
        if (sres != 0)
        {
            tin_kobj__unref(dobj);
            return (u64)sres;
        }
        if (!st.is_dir_)
        {
            tin_kobj__unref(dobj);
            return (u64)-err_notdir;
        }
        if (req.flags_ & (TIN_ABI_OPEN_WRITE | TIN_ABI_OPEN_CREAT | TIN_ABI_OPEN_TRUNC))
        {
            tin_kobj__unref(dobj);
            return (u64)-err_isdir;
        }
        if (vfs__check_dac_read(resolved) != 0)
        {
            tin_kobj__unref(dobj);
            return (u64)-err_acces;
        }
        tin_rights max_dir = dir_rights & ~TIN_RIGHT_CROSS_MOUNT;
        if (dir_rights & TIN_RIGHT_CROSS_MOUNT)
            max_dir |= TIN_RIGHT_CROSS_MOUNT;
        tin_rights granted = req.rights_ ? (req.rights_ & max_dir) : (max_dir & ~TIN_RIGHT_CROSS_MOUNT);
        if (req.rights_ && (req.rights_ & ~max_dir) != 0)
        {
            tin_kobj__unref(dobj);
            return (u64)-err_perm;
        }
        tin_handle out = TIN_HANDLE_INVALID;
        rc = tin_vfs__wrap_node(tbl, 0, _tin_kind_dir, resolved, child_mnt, granted, req.flags_, &out);
        tin_kobj__unref(dobj);
        if (rc == 0 && uaccess__to_user(req.out_h_, &out, sizeof(out)) != 0)
        {
            hnd__close(tbl, out);
            return (u64)-err_fault;
        }
        return (u64)rc;
    }
    int o_flags = 0;
    if ((req.flags_ & (TIN_ABI_OPEN_READ | TIN_ABI_OPEN_WRITE)) == (TIN_ABI_OPEN_READ | TIN_ABI_OPEN_WRITE))
        o_flags = O_RDWR;
    else if (req.flags_ & TIN_ABI_OPEN_WRITE)
        o_flags = O_WRONLY;
    else
        o_flags = O_RDONLY;
    if (req.flags_ & TIN_ABI_OPEN_CREAT)
    {
        u32 um = (cur_task && cur_task->is_ring3_) ? (cur_task->umask_ & 0777U) : 022U;
        u32 cm = (req.mode_ & 0777U) ? (req.mode_ & 0777U) : 0666U;
        cm &= ~um & 0777U;
        o_flags |= O_CREAT | 0x20000000 | (int)((cm & 0777U) << 20);
    }
    if (req.flags_ & TIN_ABI_OPEN_EXCL)
        o_flags |= O_EXCL;
    if (req.flags_ & TIN_ABI_OPEN_TRUNC)
        o_flags |= O_TRUNC;
    if (req.flags_ & TIN_ABI_OPEN_APPEND)
        o_flags |= O_APPEND;
    if (req.flags_ & TIN_ABI_FLAG_NONBLOCK)
        o_flags |= O_NONBLOCK;
    o_flags |= O_NOFOLLOW;
    struct vfs_node *node = vfs__open_node_detached(resolved, o_flags);
    if (!node)
    {
        tin_kobj__unref(dobj);
        return (u64)(sres < 0 && !(req.flags_ & TIN_ABI_OPEN_CREAT) ? sres : -err_acces);
    }
    tin_rights file_max = (dir_rights & (TIN_RIGHT_STAT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER)) | TIN_RIGHT_WAIT;
    bool is_rd_open = (req.flags_ & TIN_ABI_OPEN_READ) != 0 || !(req.flags_ & TIN_ABI_OPEN_WRITE);
    if (is_rd_open && (dir_rights & TIN_RIGHT_READ))
    {
        file_max |= TIN_RIGHT_READ | TIN_RIGHT_SEEK | TIN_RIGHT_MAP_R;
        if ((dir_rights & TIN_RIGHT_EXEC) &&
            is_unveil_ok(cur_task, resolved, UNVEIL_EXEC) &&
            !is_vfs_path_noexec(resolved) &&
            vfs__access(resolved, 1) == 0)
            file_max |= TIN_RIGHT_EXEC;
    }
    if ((req.flags_ & TIN_ABI_OPEN_WRITE) && (dir_rights & TIN_RIGHT_WRITE))
        file_max |= TIN_RIGHT_WRITE | TIN_RIGHT_SEEK | TIN_RIGHT_MAP_W;
    tin_rights granted = req.rights_ ? req.rights_ : file_max;
    if (req.rights_ && (req.rights_ & ~file_max) != 0)
    {
        vfs__rel_node(node);
        tin_kobj__unref(dobj);
        return (u64)-err_perm;
    }
    tin_handle out = TIN_HANDLE_INVALID;
    rc = tin_vfs__wrap_node(tbl, node, _tin_kind_file, resolved, child_mnt, granted, req.flags_, &out);
    vfs__rel_node(node);
    tin_kobj__unref(dobj);
    if (rc == 0 && uaccess__to_user(req.out_h_, &out, sizeof(out)) != 0)
    {
        hnd__close(tbl, out);
        return (u64)-err_fault;
    }
    return (u64)rc;
}
static u64 handle_io_rw(u64 arg1, bool is_write, bool is_pos)
{
    struct tin_io_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.len_ > (16ULL * 1024ULL * 1024ULL))
        return (u64)-err_inval;
    if (req.len_ > 0 && !req.buf_)
        return (u64)-err_fault;
    if (!req.out_n_)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    tin_rights need = (is_write ? TIN_RIGHT_WRITE : TIN_RIGHT_READ) | (is_pos ? TIN_RIGHT_SEEK : 0U);
    struct tin_kobj *obj = 0;
    u32 hflags = 0;
    rc = hnd__get(tbl, req.h_, _tin_kind_none, need, &obj, 0, &hflags);
    if (rc != 0)
        return (u64)rc;
    if (obj->kind_ == _tin_kind_sock)
    {
        if (is_pos)
        {
            tin_kobj__unref(obj);
            return (u64)-err_spipe;
        }
        usize sdone = 0;
        int sres = tin_sock__io_rw(obj, is_write, (hflags & TIN_ABI_FLAG_NONBLOCK) != 0, req.buf_, req.len_, &sdone);
        tin_kobj__unref(obj);
        if (sres == 0 && uaccess__to_user(req.out_n_, &sdone, sizeof(sdone)) != 0)
            return (u64)-err_fault;
        return (u64)sres;
    }
    if (obj->kind_ != _tin_kind_file && obj->kind_ != _tin_kind_con)
    {
        tin_kobj__unref(obj);
        return (u64)-err_badf;
    }
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    usize done = 0;
    int io_err = 0;
    u8 kbuf[4096];
    if (obj->kind_ == _tin_kind_con && !v->node_)
    {
        bool nb = (hflags & TIN_ABI_FLAG_NONBLOCK) != 0;
        if (is_pos)
            io_err = -err_spipe;
        else if (!is_write)
        {
            while (done < req.len_)
            {
                u32 chunk = (u32)((req.len_ - done > sizeof(kbuf)) ? sizeof(kbuf) : (req.len_ - done));
                int r = console__tty_read(kbuf, chunk, nb);
                if (r < 0)
                {
                    if (done == 0)
                        io_err = r;
                    break;
                }
                if (r == 0)
                    break;
                if (uaccess__to_user((u8 *)req.buf_ + done, kbuf, (u64)r) != 0)
                {
                    io_err = -err_fault;
                    break;
                }
                done += (usize)r;
                if ((u32)r < chunk || r > 0)
                    break;
            }
        }
        else
        {
            char tmp[1024];
            while (done < req.len_)
            {
                usize chunk = (req.len_ - done > 1023U) ? 1023U : (req.len_ - done);
                if (uaccess__from_user(tmp, (const u8 *)req.buf_ + done, chunk) != 0)
                {
                    if (done == 0)
                        io_err = -err_fault;
                    break;
                }
                tmp[chunk] = '\0';
                term__print(tmp);
                done += chunk;
            }
        }
    }
    else if (!v->node_)
    {
        io_err = -err_badf;
    }
    else if (is_pos && (req.off_ > 0x7FFFFFFFULL || req.len_ > 0x7FFFFFFFU || req.off_ + req.len_ > 0x7FFFFFFFULL))
    {
        io_err = -err_fbig;
    }
    else
    {
        u64 off = is_pos ? req.off_ : 0;
        if (!is_pos)
        {
            irq_flags_t lf;
            spin_lock_irqsave(&v->lock__, &lf);
            off = (v->node_->flags_ & O_APPEND) ? v->node_->size_ : v->pos_;
            spin_unlock_irqrestore(&v->lock__, lf);
        }
        while (done < req.len_)
        {
            u32 chunk = (u32)((req.len_ - done > sizeof(kbuf)) ? sizeof(kbuf) : (req.len_ - done));
            if (!is_write)
            {
                if (!v->node_->read_)
                {
                    io_err = -err_inval;
                    break;
                }
                int r = v->node_->read_(v->node_, off + done, chunk, kbuf);
                if (r < 0)
                {
                    if (done == 0)
                        io_err = r;
                    break;
                }
                if (r == 0)
                    break;
                if (uaccess__to_user((u8 *)req.buf_ + done, kbuf, (u64)r) != 0)
                {
                    io_err = -err_fault;
                    break;
                }
                done += (usize)r;
                if ((u32)r < chunk || v->node_->mode_ == 0010600)
                    break;
            }
            else
            {
                if (!v->node_->write_)
                {
                    io_err = -err_inval;
                    break;
                }
                if (v->node_->mount_ && (v->node_->mount_->flags_ & MNT_RDONLY))
                {
                    io_err = -err_rofs;
                    break;
                }
                if (uaccess__from_user(kbuf, (const u8 *)req.buf_ + done, chunk) != 0)
                {
                    if (done == 0)
                        io_err = -err_fault;
                    break;
                }
                int w = v->node_->write_(v->node_, off + done, chunk, kbuf);
                if (w < 0)
                {
                    if (done == 0)
                        io_err = w;
                    break;
                }
                if (w == 0)
                    break;
                if (v->node_->inode_)
                {
                    page_cache__sync_write(v->node_->dev_, v->node_->inode_, off + done, (u32)w, kbuf);
                    elf__exec_cache_inval_ino(v->node_->dev_, v->node_->inode_);
                    elf__dyn_cache_inval_ino(v->node_->dev_, v->node_->inode_);
                    posix__hash_cache_inval_ino(v->node_->dev_, v->node_->inode_);
                }
                done += (usize)w;
                if ((u32)w < chunk)
                    break;
            }
        }
        if (!is_pos && done > 0 && v->node_->mode_ != 0010600 && !v->node_->is_pty_)
        {
            irq_flags_t lf;
            spin_lock_irqsave(&v->lock__, &lf);
            v->pos_ = off + done;
            if (is_write && v->pos_ > v->node_->size_)
                v->node_->size_ = (u32)v->pos_;
            spin_unlock_irqrestore(&v->lock__, lf);
        }
    }
    tin_kobj__unref(obj);
    if (io_err == 0 && uaccess__to_user(req.out_n_, &done, sizeof(done)) != 0)
        return (u64)-err_fault;
    return (u64)io_err;
}
u64 sys_tin__io_read(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_io_rw(a1, false, false);
}
u64 sys_tin__io_write(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_io_rw(a1, true, false);
}
u64 sys_tin__io_pread(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_io_rw(a1, false, true);
}
u64 sys_tin__io_pwrite(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_io_rw(a1, true, true);
}
u64 sys_tin__pipe_create(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    u32 flags = (u32)arg1;
    tin_handle *user_pair = (tin_handle *)arg2;
    if ((flags & ~TIN_ABI_FLAG_NONBLOCK) != 0)
        return (u64)-err_inval;
    if (!user_pair)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_nomem;
    struct vfs_node *rn = 0;
    struct vfs_node *wn = 0;
    int rc = mk_pipe_nodes(&rn, &wn);
    if (rc != 0)
        return (u64)rc;
    if (flags & TIN_ABI_FLAG_NONBLOCK)
    {
        rn->flags_ |= O_NONBLOCK;
        wn->flags_ |= O_NONBLOCK;
    }
    tin_handle hs[2] = {0, 0};
    rc = tin_vfs__wrap_node(tbl, rn, _tin_kind_file, "", 0, TIN_RIGHT_READ | TIN_RIGHT_STAT | TIN_RIGHT_WAIT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER, flags, &hs[0]);
    vfs__rel_node(rn);
    if (rc != 0)
    {
        vfs__rel_node(wn);
        return (u64)rc;
    }
    rc = tin_vfs__wrap_node(tbl, wn, _tin_kind_file, "", 0, TIN_RIGHT_WRITE | TIN_RIGHT_STAT | TIN_RIGHT_WAIT | TIN_RIGHT_DUP | TIN_RIGHT_TRANSFER, flags, &hs[1]);
    vfs__rel_node(wn);
    if (rc != 0)
    {
        hnd__close(tbl, hs[0]);
        return (u64)rc;
    }
    if (uaccess__to_user(user_pair, hs, sizeof(hs)) != 0)
    {
        hnd__close(tbl, hs[0]);
        hnd__close(tbl, hs[1]);
        return (u64)-err_fault;
    }
    return 0;
}
u64 sys_tin__fs_stat(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (!arg2)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_none, TIN_RIGHT_STAT, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    if (obj->kind_ != _tin_kind_file && obj->kind_ != _tin_kind_dir && obj->kind_ != _tin_kind_con)
    {
        tin_kobj__unref(obj);
        return (u64)-err_badf;
    }
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    struct stat kst;
    memset(&kst, 0, sizeof(kst));
    if (v->root_path_[0])
    {
        if (obj->kind_ == _tin_kind_dir)
        {
            rc = check_dir_root_pinned(v);
            if (rc == 0 && !is_unveil_safe_ok(cur_task, v->root_path_, UNVEIL_READ))
                rc = -err_acces;
        }
        else if (!is_unveil_safe_ok(cur_task, v->root_path_, UNVEIL_READ))
        {
            rc = -err_acces;
        }
        if (rc == 0)
            rc = v->is_lstat_ ? vfs__lstat(v->root_path_, &kst) : vfs__stat(v->root_path_, &kst);
    }
    else if (v->node_)
    {
        kst.size_ = v->node_->size_;
        kst.mode_ = v->node_->mode_;
        kst.uid_ = v->node_->uid_;
        kst.gid_ = v->node_->gid_;
        kst.mtime_ = v->node_->mtime_;
        kst.st_dev_ = v->node_->dev_;
        kst.st_ino_ = v->node_->inode_;
        kst.is_dir_ = (v->node_->mode_ & 0040000U) ? 1 : 0;
    }
    else
    {
        kst.mode_ = 0020620U;
    }
    tin_kobj__unref(obj);
    if (rc != 0)
        return (u64)rc;
    struct tin_fs_stat_data out;
    memset(&out, 0, sizeof(out));
    out.size_ = sizeof(out);
    out.st_size_ = kst.size_;
    out.mode_ = kst.mode_;
    out.uid_ = kst.uid_;
    out.gid_ = kst.gid_;
    out.mtime_ = kst.mtime_;
    out.dev_ = kst.st_dev_;
    out.ino_ = kst.st_ino_;
    out.is_dir_ = kst.is_dir_ ? 1U : 0U;
    out.is_symlink_ = ((kst.mode_ & 0170000U) == 0120000U) ? 1U : 0U;
    if (uaccess__to_user((void *)arg2, &out, sizeof(out)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__fs_readdir(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_fs_readdir_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.cap_ > 128U)
        req.cap_ = 128U;
    if ((req.cap_ > 0 && !req.entries_) || !req.cookie_ || !req.out_n_)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    rc = hnd__get(tbl, req.dir_, _tin_kind_dir, TIN_RIGHT_READ, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    rc = check_dir_root_pinned(v);
    if (rc != 0 || !is_unveil_safe_ok(cur_task, v->root_path_, UNVEIL_READ))
    {
        tin_kobj__unref(obj);
        return (u64)(rc != 0 ? rc : -err_acces);
    }
    u64 cookie = 0;
    if (uaccess__from_user(&cookie, req.cookie_, sizeof(cookie)) != 0)
    {
        tin_kobj__unref(obj);
        return (u64)-err_fault;
    }
    struct vfs_dirent *kents = (struct vfs_dirent *)malloc_kern(sizeof(struct vfs_dirent) * 128U);
    if (!kents)
    {
        tin_kobj__unref(obj);
        return (u64)-err_nomem;
    }
    int total = vfs__readdir(v->root_path_, kents, 128);
    tin_kobj__unref(obj);
    if (total < 0)
    {
        mfree_kern(kents);
        return (u64)total;
    }
    usize out_n = 0;
    if (cookie < (u64)total && req.cap_ > 0)
    {
        usize avail = (usize)((u64)total - cookie);
        usize take = (avail < req.cap_) ? avail : req.cap_;
        for (usize i = 0; i < take; i++)
        {
            struct tin_fs_dirent_data de;
            memset(&de, 0, sizeof(de));
            strncpy(de.name_, kents[cookie + i].name_, sizeof(de.name_) - 1);
            de.size_ = kents[cookie + i].size_;
            de.is_dir_ = kents[cookie + i].is_dir_ ? 1U : 0U;
            if (uaccess__to_user(&req.entries_[i], &de, sizeof(de)) != 0)
            {
                mfree_kern(kents);
                return (u64)-err_fault;
            }
            out_n++;
        }
        cookie += out_n;
    }
    mfree_kern(kents);
    if (uaccess__to_user(req.cookie_, &cookie, sizeof(cookie)) != 0 ||
        uaccess__to_user(req.out_n_, &out_n, sizeof(out_n)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__fs_mkdir(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_fs_path_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.flags_ != 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *dobj = 0;
    tin_rights dr = 0;
    rc = hnd__get(tbl, req.dir_, _tin_kind_dir, TIN_RIGHT_CREATE, &dobj, &dr, 0);
    if (rc != 0)
        return (u64)rc;
    char rel[TIN_ABI_PATH_MAX];
    char resolved[TIN_ABI_PATH_MAX];
    rc = copy_user_rel_path(req.path_, req.path_len_, false, rel, sizeof(rel));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)dobj, dr, rel, false, false, resolved, sizeof(resolved));
    tin_kobj__unref(dobj);
    if (rc != 0)
        return (u64)rc;
    if (!is_unveil_ok(cur_task, resolved, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    u32 mode = (req.mode_ & 0777U) ? (req.mode_ & 0777U) : 0777U;
    return (u64)vfs__mkdir_mode(resolved, mode);
}
u64 sys_tin__fs_unlink(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_fs_path_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.flags_ != 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *dobj = 0;
    tin_rights dr = 0;
    rc = hnd__get(tbl, req.dir_, _tin_kind_dir, TIN_RIGHT_UNLINK, &dobj, &dr, 0);
    if (rc != 0)
        return (u64)rc;
    char rel[TIN_ABI_PATH_MAX];
    char resolved[TIN_ABI_PATH_MAX];
    rc = copy_user_rel_path(req.path_, req.path_len_, false, rel, sizeof(rel));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)dobj, dr, rel, false, false, resolved, sizeof(resolved));
    tin_kobj__unref(dobj);
    if (rc != 0)
        return (u64)rc;
    if (!is_unveil_ok(cur_task, resolved, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__unlink(resolved);
}
u64 sys_tin__fs_rename(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_fs_two_path_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.flags_ != 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *d1 = 0;
    struct tin_kobj *d2 = 0;
    tin_rights r1 = 0;
    tin_rights r2 = 0;
    rc = hnd__get(tbl, req.old_dir_, _tin_kind_dir, TIN_RIGHT_UNLINK, &d1, &r1, 0);
    if (rc != 0)
        return (u64)rc;
    rc = hnd__get(tbl, req.new_dir_, _tin_kind_dir, TIN_RIGHT_CREATE | TIN_RIGHT_UNLINK, &d2, &r2, 0);
    if (rc != 0)
    {
        tin_kobj__unref(d1);
        return (u64)rc;
    }
    char rel1[TIN_ABI_PATH_MAX], rel2[TIN_ABI_PATH_MAX];
    char res1[TIN_ABI_PATH_MAX], res2[TIN_ABI_PATH_MAX];
    rc = copy_user_rel_path(req.old_path_, req.old_len_, false, rel1, sizeof(rel1));
    if (rc == 0)
        rc = copy_user_rel_path(req.new_path_, req.new_len_, false, rel2, sizeof(rel2));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)d1, r1, rel1, false, false, res1, sizeof(res1));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)d2, r2, rel2, false, false, res2, sizeof(res2));
    tin_kobj__unref(d2);
    tin_kobj__unref(d1);
    if (rc != 0)
        return (u64)rc;
    if (!is_unveil_ok(cur_task, res1, UNVEIL_CREATE | UNVEIL_WRITE) ||
        !is_unveil_ok(cur_task, res2, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__rename(res1, res2);
}
u64 sys_tin__fs_link(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_fs_two_path_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.flags_ != 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *d1 = 0;
    struct tin_kobj *d2 = 0;
    tin_rights r1 = 0;
    tin_rights r2 = 0;
    rc = hnd__get(tbl, req.old_dir_, _tin_kind_dir, TIN_RIGHT_LOOKUP, &d1, &r1, 0);
    if (rc != 0)
        return (u64)rc;
    rc = hnd__get(tbl, req.new_dir_, _tin_kind_dir, TIN_RIGHT_CREATE, &d2, &r2, 0);
    if (rc != 0)
    {
        tin_kobj__unref(d1);
        return (u64)rc;
    }
    char rel1[TIN_ABI_PATH_MAX], rel2[TIN_ABI_PATH_MAX];
    char res1[TIN_ABI_PATH_MAX], res2[TIN_ABI_PATH_MAX];
    rc = copy_user_rel_path(req.old_path_, req.old_len_, false, rel1, sizeof(rel1));
    if (rc == 0)
        rc = copy_user_rel_path(req.new_path_, req.new_len_, false, rel2, sizeof(rel2));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)d1, r1, rel1, false, false, res1, sizeof(res1));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)d2, r2, rel2, false, false, res2, sizeof(res2));
    tin_kobj__unref(d2);
    tin_kobj__unref(d1);
    if (rc != 0)
        return (u64)rc;
    if (!is_unveil_ok(cur_task, res1, UNVEIL_READ) ||
        !is_unveil_ok(cur_task, res2, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__link(res1, res2);
}
u64 sys_tin__fs_symlink(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_fs_two_path_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.flags_ != 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *d2 = 0;
    tin_rights r2 = 0;
    rc = hnd__get(tbl, req.new_dir_, _tin_kind_dir, TIN_RIGHT_CREATE, &d2, &r2, 0);
    if (rc != 0)
        return (u64)rc;
    char target[TIN_ABI_PATH_MAX], rel_link[TIN_ABI_PATH_MAX], res_link[TIN_ABI_PATH_MAX];
    rc = copy_user_rel_path(req.old_path_, req.old_len_, false, target, sizeof(target));
    if (rc == 0)
        rc = copy_user_rel_path(req.new_path_, req.new_len_, false, rel_link, sizeof(rel_link));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)d2, r2, rel_link, false, false, res_link, sizeof(res_link));
    tin_kobj__unref(d2);
    if (rc != 0)
        return (u64)rc;
    if (!is_unveil_ok(cur_task, res_link, UNVEIL_CREATE | UNVEIL_WRITE))
        return (u64)-err_acces;
    return (u64)vfs__symlink(target, res_link);
}
u64 sys_tin__fs_readlink(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    struct tin_fs_readlink_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (!req.out_buf_ || !req.out_len_)
        return (u64)-err_fault;
    if (req.cap_ == 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *dobj = 0;
    tin_rights dr = 0;
    rc = hnd__get(tbl, req.dir_, _tin_kind_dir, TIN_RIGHT_LOOKUP, &dobj, &dr, 0);
    if (rc != 0)
        return (u64)rc;
    char rel[TIN_ABI_PATH_MAX], resolved[TIN_ABI_PATH_MAX];
    rc = copy_user_rel_path(req.path_, req.path_len_, false, rel, sizeof(rel));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)dobj, dr, rel, false, false, resolved, sizeof(resolved));
    tin_kobj__unref(dobj);
    if (rc != 0)
        return (u64)rc;
    if (!is_unveil_ok(cur_task, resolved, UNVEIL_READ))
        return (u64)-err_acces;
    char kbuf[TIN_ABI_PATH_MAX];
    int cap = (req.cap_ > sizeof(kbuf)) ? (int)sizeof(kbuf) : (int)req.cap_;
    int rlen = vfs__readlink(resolved, kbuf, cap);
    if (rlen < 0)
        return (u64)rlen;
    usize olen = (usize)rlen;
    if (olen > 0 && uaccess__to_user(req.out_buf_, kbuf, olen) != 0)
        return (u64)-err_fault;
    if (uaccess__to_user(req.out_len_, &olen, sizeof(olen)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__fs_truncate(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (arg2 > 0xFFFFFFFFULL)
        return (u64)-err_fbig;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_file, TIN_RIGHT_WRITE, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    if (!v->node_ || !v->node_->truncate_)
    {
        tin_kobj__unref(obj);
        return (u64)-err_inval;
    }
    if (v->node_->mount_ && (v->node_->mount_->flags_ & MNT_RDONLY))
    {
        tin_kobj__unref(obj);
        return (u64)-err_rofs;
    }
    rc = v->node_->truncate_(v->node_, arg2);
    if (rc == 0 && v->node_->inode_)
    {
        page_cache__truncate(v->node_->dev_, v->node_->inode_, arg2);
        elf__exec_cache_inval_ino(v->node_->dev_, v->node_->inode_);
        elf__dyn_cache_inval_ino(v->node_->dev_, v->node_->inode_);
        posix__hash_cache_inval_ino(v->node_->dev_, v->node_->inode_);
    }
    tin_kobj__unref(obj);
    return (u64)rc;
}
u64 sys_tin__fs_sync(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg1;
    (void)arg2;
    (void)arg3;
    vfs__sync();
    return 0;
}
static u64 handle_fs_meta(u64 arg1, int op)
{
    struct tin_fs_meta_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.flags_ != 0 && op != 2)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *dobj = 0;
    tin_rights dr = 0;
    rc = hnd__get(tbl, req.dir_, _tin_kind_dir, TIN_RIGHT_ADMIN, &dobj, &dr, 0);
    if (rc != 0)
        return (u64)rc;
    char rel[TIN_ABI_PATH_MAX], resolved[TIN_ABI_PATH_MAX];
    rc = copy_user_rel_path(req.path_, req.path_len_, true, rel, sizeof(rel));
    if (rc == 0)
        rc = tin_vfs__resolve_beneath((struct tin_vfs_obj *)dobj, dr, rel, true, true, resolved, sizeof(resolved));
    tin_kobj__unref(dobj);
    if (rc != 0)
        return (u64)rc;
    if (!is_unveil_ok(cur_task, resolved, UNVEIL_WRITE))
        return (u64)-err_acces;
    if (op == 0)
        return (u64)vfs__chmod(resolved, req.mode_);
    if (op == 1)
        return (u64)vfs__chown(resolved, req.uid_, req.gid_);
    return (u64)vfs__setflags(resolved, req.flags_);
}
u64 sys_tin__fs_chmod(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_fs_meta(a1, 0);
}
u64 sys_tin__fs_chown(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_fs_meta(a1, 1);
}
u64 sys_tin__fs_chflags(u64 a1, u64 a2, u64 a3)
{
    (void)a2;
    (void)a3;
    return handle_fs_meta(a1, 2);
}
u64 sys_tin__fs_statvfs(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (!arg2)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_none, TIN_RIGHT_STAT, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    if (obj->kind_ != _tin_kind_file && obj->kind_ != _tin_kind_dir)
    {
        tin_kobj__unref(obj);
        return (u64)-err_badf;
    }
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    const char *rel = 0;
    struct vfs_mount *m = 0;
    if (v->pin_mnt_ && is_vfs_mount_alive(v->pin_mnt_, v->pin_mnt_id_) && vfs__mount_try_ref(v->pin_mnt_))
        m = v->pin_mnt_;
    else
        m = vfs__resolve_mount_ref(v->root_path_[0] ? v->root_path_ : "/", &rel);
    usize user_sz = 0;
    if (uaccess__from_user(&user_sz, (const void *)arg2, sizeof(user_sz)) != 0)
    {
        if (m)
            vfs__mount_dec_ref(m);
        tin_kobj__unref(obj);
        return (u64)-err_fault;
    }
    const usize legacy_sz = sizeof(usize) + 5U * sizeof(u64);
    if (user_sz == 0)
        user_sz = legacy_sz;
    if (user_sz < legacy_sz)
    {
        if (m)
            vfs__mount_dec_ref(m);
        tin_kobj__unref(obj);
        return (u64)-err_inval;
    }
    struct tin_fs_statvfs_data out;
    memset(&out, 0, sizeof(out));
    usize copy_sz = (user_sz >= sizeof(out)) ? sizeof(out) : legacy_sz;
    out.size_ = copy_sz;
    if (m && m->ops_ && m->ops_->statvfs_)
    {
        u64 bs = 0, bl = 0, bf = 0, ba = 0, fl = 0, ff = 0;
        if (m->ops_->statvfs_(m, &bs, &bl, &bf, &ba, &fl, &ff) == 0 && bs > 0)
        {
            out.bsize_ = bs;
            out.blocks_ = bl;
            out.bfree_ = bf;
            out.bavail_ = ba;
            out.inodes_ = fl;
            out.ifree_ = ff;
        }
    }
    if (out.bsize_ == 0)
    {
        out.bsize_ = 4096;
        out.blocks_ = 0;
        out.bfree_ = 0;
        out.bavail_ = 0;
        out.inodes_ = 0;
        out.ifree_ = 0;
    }
    if (m)
    {
        out.fsid_ = m->mount_id_;
        if (m->flags_ & MNT_RDONLY)
            out.flags_ |= 1ULL;
        if (m->flags_ & MNT_NOSUID)
            out.flags_ |= 2ULL;
        vfs__mount_dec_ref(m);
    }
    tin_kobj__unref(obj);
    if (uaccess__to_user((void *)arg2, &out, copy_sz) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__sys_mount(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg2;
    (void)arg3;
    if (cur_task && cur_task->is_ring3_)
    {
        if (cur_task->euid_ != 0 || cur_task->is_unveil_active_ ||
            (cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0'))
            return (u64)-err_perm;
    }
    struct tin_mount_req req;
    int rc = uaccess__copy_ext(&req, sizeof(req), (const void *)arg1, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if (req.flags_ != 0)
        return (u64)-err_inval;
    char dev[64], target[TIN_ABI_PATH_MAX], fstype[32];
    if (copy_user_rel_path(req.dev_, req.dev_len_, false, dev, sizeof(dev)) != 0 ||
        copy_user_rel_path(req.target_, req.target_len_, false, target, sizeof(target)) != 0 ||
        copy_user_rel_path(req.fstype_, req.fstype_len_, true, fstype, sizeof(fstype)) != 0)
        return (u64)-err_inval;
    return (u64)vfs__mount_blkdev(dev, target, fstype);
}
u64 sys_tin__sys_umount(u64 arg1, u64 arg2, u64 arg3)
{
    if (cur_task && cur_task->is_ring3_)
    {
        if (cur_task->euid_ != 0 || cur_task->is_unveil_active_ ||
            (cur_task->root_dir_[0] == '/' && cur_task->root_dir_[1] != '\0'))
            return (u64)-err_perm;
    }
    if ((u32)arg3 != 0)
        return (u64)-err_inval;
    char target[TIN_ABI_PATH_MAX];
    int rc = copy_user_rel_path((const char *)arg1, (usize)arg2, false, target, sizeof(target));
    if (rc != 0)
        return (u64)rc;
    return (u64)vfs__unmount(target);
}
u64 sys_tin__con_get_mode(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (!arg2)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_con, TIN_RIGHT_STAT, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    struct termios t;
    memset(&t, 0, sizeof(t));
    if (v->node_ && v->node_->ioctl_)
        rc = v->node_->ioctl_(v->node_, TCGETS, &t);
    else
        rc = console__tcgets(&t);
    tin_kobj__unref(obj);
    if (rc != 0)
        return (u64)rc;
    struct tin_con_mode_data md;
    memset(&md, 0, sizeof(md));
    md.size_ = sizeof(md);
    if (t.c_lflag & ICANON)
        md.flags_ |= TIN_ABI_CON_CANON;
    if (t.c_lflag & ECHO)
        md.flags_ |= TIN_ABI_CON_ECHO;
    if (t.c_lflag & ISIG)
        md.flags_ |= TIN_ABI_CON_SIG;
    if (t.c_oflag & OPOST)
        md.flags_ |= TIN_ABI_CON_OPOST;
    if (uaccess__to_user((void *)arg2, &md, sizeof(md)) != 0)
        return (u64)-err_fault;
    return 0;
}
u64 sys_tin__con_set_mode(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    struct tin_con_mode_data md;
    int rc = uaccess__copy_ext(&md, sizeof(md), (const void *)arg2, 4096ULL);
    if (rc != 0)
        return (u64)rc;
    if ((md.flags_ & ~TIN_ABI_CON_ALL) != 0)
        return (u64)-err_inval;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_con, TIN_RIGHT_WRITE, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    struct termios t;
    memset(&t, 0, sizeof(t));
    if (v->node_ && v->node_->ioctl_)
        rc = v->node_->ioctl_(v->node_, TCGETS, &t);
    else
        rc = console__tcgets(&t);
    if (rc == 0)
    {
        t.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG);
        if (md.flags_ & TIN_ABI_CON_CANON)
            t.c_lflag |= ICANON;
        if (md.flags_ & TIN_ABI_CON_ECHO)
            t.c_lflag |= ECHO;
        if (md.flags_ & TIN_ABI_CON_SIG)
            t.c_lflag |= ISIG;
        if (md.flags_ & TIN_ABI_CON_OPOST)
            t.c_oflag |= OPOST;
        else
            t.c_oflag &= ~(tcflag_t)OPOST;
        if (v->node_ && v->node_->ioctl_)
            rc = v->node_->ioctl_(v->node_, TCSETS, &t);
        else
            rc = console__tcsets(&t);
    }
    tin_kobj__unref(obj);
    return (u64)rc;
}
u64 sys_tin__con_get_size(u64 arg1, u64 arg2, u64 arg3)
{
    (void)arg3;
    if (!arg2)
        return (u64)-err_fault;
    struct hnd_table *tbl = tin_hnd__ensure_cur_table();
    if (!tbl)
        return (u64)-err_badf;
    struct tin_kobj *obj = 0;
    int rc = hnd__get(tbl, (tin_handle)arg1, _tin_kind_con, TIN_RIGHT_STAT, &obj, 0, 0);
    if (rc != 0)
        return (u64)rc;
    struct tin_vfs_obj *v = (struct tin_vfs_obj *)obj;
    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    if (v->node_ && v->node_->ioctl_)
        rc = v->node_->ioctl_(v->node_, TIOCGWINSZ, &ws);
    else
        rc = console__fetch_winsize(&ws);
    tin_kobj__unref(obj);
    if (rc != 0)
        return (u64)rc;
    struct tin_con_size_data sz;
    memset(&sz, 0, sizeof(sz));
    sz.size_ = sizeof(sz);
    sz.rows_ = ws.ws_row;
    sz.cols_ = ws.ws_col;
    if (uaccess__to_user((void *)arg2, &sz, sizeof(sz)) != 0)
        return (u64)-err_fault;
    return 0;
}

// end