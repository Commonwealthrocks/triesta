// tin_fs.c
// last updated: 20/11/2026
#include <stdlib.h>
#include <triesta/fs.h>
#include <triesta/handle.h>
#include <triesta/io.h>
#include <triesta/path.h>
#include <triesta/proc.h>
#include <triesta/raw.h>
#include "tin_abi_req.h"
static tin_handle cur_root_slot(void)
{
    const tin_startinfo *si = tin_startinfo_get();
    if (!si)
        return TIN_HANDLE_INVALID;
    return si->slots_[4];
}
tin_status tin_fs_open(tin_handle dir, const char *path, usize path_len, u32 flags, tin_rights rights, u32 mode, tin_handle *out_h)
{
    if (!out_h || (path_len > 0 && !path))
        return -err_fault;
    *out_h = TIN_HANDLE_INVALID;
    struct tin_fs_open_req req;
    req.size_ = sizeof(req);
    req.dir_ = dir;
    req.path_ = path;
    req.path_len_ = path_len;
    req.flags_ = flags;
    req.rights_ = rights;
    req.mode_ = mode;
    req.out_h_ = out_h;
    return (tin_status)tin_raw_call1(SYS_TIN_FS_OPEN, (i64)&req);
}
tin_status tin_fs_open_abs(const char *path, usize path_len, u32 flags, tin_rights rights, u32 mode, tin_handle *out_h)
{
    if (!out_h || !path)
        return -err_fault;
    tin_handle root = cur_root_slot();
    if (root == TIN_HANDLE_INVALID)
        return -err_acces;
    char norm[256];
    usize nlen = 0;
    tin_status rc = tin_path_resolve(path, path_len, (const tin_path_ctx *)0, norm, sizeof(norm), &nlen);
    if (rc != 0)
        return rc;
    if (norm[0] != '/')
        return -err_inval;
    return tin_fs_open(root, norm, nlen, flags, rights, mode, out_h);
}
tin_status tin_fs_stat(tin_handle h, tin_stat *out_st)
{
    if (!out_st)
        return -err_fault;
    out_st->size_ = sizeof(*out_st);
    return (tin_status)tin_raw_call2(SYS_TIN_FS_STAT, (i64)h, (i64)out_st);
}
tin_status tin_fs_statvfs(tin_handle h, tin_statvfs *out_sv)
{
    if (!out_sv)
        return -err_fault;
    out_sv->size_ = sizeof(*out_sv);
    return (tin_status)tin_raw_call2(SYS_TIN_FS_STATVFS, (i64)h, (i64)out_sv);
}
tin_status tin_fs_readdir(tin_handle dir, tin_fs_dirent *out_entries, usize cap, u64 *cookie, usize *out_n)
{
    if ((cap > 0 && !out_entries) || !cookie || !out_n)
        return -err_fault;
    struct tin_fs_readdir_req req;
    req.size_ = sizeof(req);
    req.dir_ = dir;
    req.entries_ = out_entries;
    req.cap_ = cap;
    req.cookie_ = cookie;
    req.out_n_ = out_n;
    return (tin_status)tin_raw_call1(SYS_TIN_FS_READDIR, (i64)&req);
}
static tin_status do_path_op(i64 sysno, tin_handle dir, const char *path, usize path_len, u32 mode)
{
    if (!path && path_len > 0)
        return -err_fault;
    struct tin_fs_path_req req;
    req.size_ = sizeof(req);
    req.dir_ = dir;
    req.path_ = path;
    req.path_len_ = path_len;
    req.mode_ = mode;
    req.flags_ = 0;
    return (tin_status)tin_raw_call1(sysno, (i64)&req);
}
tin_status tin_fs_mkdir(tin_handle dir, const char *path, usize path_len, u32 mode)
{
    return do_path_op(SYS_TIN_FS_MKDIR, dir, path, path_len, mode);
}
tin_status tin_fs_unlink(tin_handle dir, const char *path, usize path_len)
{
    return do_path_op(SYS_TIN_FS_UNLINK, dir, path, path_len, 0);
}
static tin_status do_two_path_op(i64 sysno, tin_handle old_dir, const char *old_path, usize old_len, tin_handle new_dir, const char *new_path, usize new_len)
{
    if ((!old_path && old_len > 0) || (!new_path && new_len > 0))
        return -err_fault;
    struct tin_fs_two_path_req req;
    req.size_ = sizeof(req);
    req.old_dir_ = old_dir;
    req.old_path_ = old_path;
    req.old_len_ = old_len;
    req.new_dir_ = new_dir;
    req.new_path_ = new_path;
    req.new_len_ = new_len;
    req.flags_ = 0;
    return (tin_status)tin_raw_call1(sysno, (i64)&req);
}
tin_status tin_fs_rename(tin_handle old_dir, const char *old_path, usize old_len, tin_handle new_dir, const char *new_path, usize new_len)
{
    return do_two_path_op(SYS_TIN_FS_RENAME, old_dir, old_path, old_len, new_dir, new_path, new_len);
}
tin_status tin_fs_link(tin_handle old_dir, const char *old_path, usize old_len, tin_handle new_dir, const char *new_path, usize new_len)
{
    return do_two_path_op(SYS_TIN_FS_LINK, old_dir, old_path, old_len, new_dir, new_path, new_len);
}
tin_status tin_fs_symlink(const char *target, usize target_len, tin_handle link_dir, const char *link_path, usize link_len)
{
    return do_two_path_op(SYS_TIN_FS_SYMLINK, TIN_HANDLE_INVALID, target, target_len, link_dir, link_path, link_len);
}
tin_status tin_fs_readlink(tin_handle dir, const char *path, usize path_len, char *out_buf, usize cap, usize *out_len)
{
    if (!path || (cap > 0 && !out_buf) || !out_len)
        return -err_fault;
    struct tin_fs_readlink_req req;
    req.size_ = sizeof(req);
    req.dir_ = dir;
    req.path_ = path;
    req.path_len_ = path_len;
    req.out_buf_ = out_buf;
    req.cap_ = cap;
    req.out_len_ = out_len;
    return (tin_status)tin_raw_call1(SYS_TIN_FS_READLINK, (i64)&req);
}
tin_status tin_fs_truncate(tin_handle h, u64 length)
{
    return (tin_status)tin_raw_call2(SYS_TIN_FS_TRUNCATE, (i64)h, (i64)length);
}
tin_status tin_fs_sync(tin_handle h)
{
    return (tin_status)tin_raw_call1(SYS_TIN_FS_SYNC, (i64)h);
}
tin_status tin_fs_chmod(tin_handle dir, const char *path, usize path_len, u32 mode)
{
    if (!path && path_len > 0)
        return -err_fault;
    struct tin_fs_meta_req req;
    req.size_ = sizeof(req);
    req.dir_ = dir;
    req.path_ = path;
    req.path_len_ = path_len;
    req.mode_ = mode;
    req.uid_ = 0;
    req.gid_ = 0;
    req.flags_ = 0;
    return (tin_status)tin_raw_call1(SYS_TIN_FS_CHMOD, (i64)&req);
}
tin_status tin_fs_chown(tin_handle dir, const char *path, usize path_len, u32 uid, u32 gid)
{
    if (!path && path_len > 0)
        return -err_fault;
    struct tin_fs_meta_req req;
    req.size_ = sizeof(req);
    req.dir_ = dir;
    req.path_ = path;
    req.path_len_ = path_len;
    req.mode_ = 0;
    req.uid_ = uid;
    req.gid_ = gid;
    req.flags_ = 0;
    return (tin_status)tin_raw_call1(SYS_TIN_FS_CHOWN, (i64)&req);
}
tin_status tin_fs_chflags(tin_handle dir, const char *path, usize path_len, u32 flags)
{
    if (!path && path_len > 0)
        return -err_fault;
    struct tin_fs_meta_req req;
    req.size_ = sizeof(req);
    req.dir_ = dir;
    req.path_ = path;
    req.path_len_ = path_len;
    req.mode_ = 0;
    req.uid_ = 0;
    req.gid_ = 0;
    req.flags_ = flags;
    return (tin_status)tin_raw_call1(SYS_TIN_FS_CHFLAGS, (i64)&req);
}
tin_status tin_file_read_all_abs(const char *path, usize path_len, void **out_buf, usize *out_size)
{
    if (!path || !out_buf || !out_size)
        return -err_fault;
    *out_buf = (void *)0;
    *out_size = 0;
    tin_handle fh = TIN_HANDLE_INVALID;
    tin_status rc = tin_fs_open_abs(path, path_len, TIN_OPEN_READ, TIN_RIGHT_READ | TIN_RIGHT_STAT, 0, &fh);
    if (rc != 0)
        return rc;
    tin_stat st;
    rc = tin_fs_stat(fh, &st);
    if (rc != 0)
    {
        tin_handle_close(fh);
        return rc;
    }
    if (st.st_size_ > 64ULL * 1024ULL * 1024ULL)
    {
        tin_handle_close(fh);
        return -err_fbig;
    }
    usize cap = (usize)st.st_size_;
    u8 *buf = (u8 *)malloc((size_t)(cap + 1));
    if (!buf)
    {
        tin_handle_close(fh);
        return -err_nomem;
    }
    usize got = 0;
    while (got < cap)
    {
        usize step = 0;
        rc = tin_io_read(fh, buf + got, cap - got, &step);
        if (rc != 0)
        {
            free(buf);
            tin_handle_close(fh);
            return rc;
        }
        if (step == 0)
            break;
        got += step;
    }
    buf[got] = '\0';
    tin_handle_close(fh);
    *out_buf = buf;
    *out_size = got;
    return 0;
}
tin_status tin_file_write_all_abs(const char *path, usize path_len, const void *data, usize size)
{
    if (!path || (size > 0 && !data))
        return -err_fault;
    tin_handle fh = TIN_HANDLE_INVALID;
    tin_status rc = tin_fs_open_abs(path, path_len, TIN_OPEN_WRITE | TIN_OPEN_CREAT | TIN_OPEN_TRUNC, TIN_RIGHT_WRITE | TIN_RIGHT_STAT, 0644U, &fh);
    if (rc != 0)
        return rc;
    const u8 *p = (const u8 *)data;
    usize sent = 0;
    while (sent < size)
    {
        usize step = 0;
        rc = tin_io_write(fh, p + sent, size - sent, &step);
        if (rc != 0)
        {
            tin_handle_close(fh);
            return rc;
        }
        if (step == 0)
        {
            tin_handle_close(fh);
            return -err_io;
        }
        sent += step;
    }
    tin_handle_close(fh);
    return 0;
}

// end