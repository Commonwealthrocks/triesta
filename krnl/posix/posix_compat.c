// posix_compat.c
// last updated: 17/11/2026
#include "posix_compat.h"
#include "core/serial.h"
#include "dlib/string.h"
int posix__check_perm(struct task *task)
{
    if (!task)
        return -err_perm;
    if (!task->is_ring3_ || task->euid_ == 0)
        return 0;
    if (task->is_posix_allowed_)
        return 0;
    return -err_perm;
}
int posix__err_from_tin(int tin_err)
{
    if (tin_err >= 0)
        return 0;
    int abs_err = -tin_err;
    switch (abs_err)
    {
    case 1:
        return err_perm;
    case 2:
        return err_noent;
    case 3:
        return err_srch;
    case 4:
        return err_intr;
    case 5:
        return err_io;
    case 6:
        return err_nxio;
    case 7:
        return err_2big;
    case 8:
        return err_noexec;
    case 9:
        return err_badf;
    case 10:
        return err_child;
    case 11:
        return err_again;
    case 12:
        return err_nomem;
    case 13:
        return err_acces;
    case 14:
        return err_fault;
    case 16:
        return err_busy;
    case 17:
        return err_exist;
    case 18:
        return err_xdev;
    case 19:
        return err_nodev;
    case 20:
        return err_notdir;
    case 21:
        return err_isdir;
    case 22:
        return err_inval;
    case 23:
        return err_nfile;
    case 24:
        return err_mfile;
    case 25:
        return err_notty;
    case 27:
        return err_fbig;
    case 28:
        return err_nospc;
    case 29:
        return err_spipe;
    case 30:
        return err_rofs;
    case 31:
        return err_mlink;
    case 32:
        return err_pipe;
    case 33:
        return err_dom;
    case 34:
        return err_range;
    case 39:
        return err_notempty;
    case 110:
        return err_timedout;
    default:
        return err_inval;
    }
}
int posix__err_to_tin(int posix_err)
{
    if (posix_err <= 0)
        return 0;
    return -posix_err;
}
int posix__flags_to_tin(int posix_flags)
{
    int tin = 0;
    int acc = posix_flags & O_ACCMODE;
    if (acc == O_RDONLY)
        tin |= 0x0000;
    else if (acc == O_WRONLY)
        tin |= 0x0001;
    else if (acc == O_RDWR)
        tin |= 0x0002;
    if (posix_flags & O_CREAT)
        tin |= 0x0040;
    if (posix_flags & O_TRUNC)
        tin |= 0x0200;
    if (posix_flags & O_APPEND)
        tin |= 0x0400;
    if (posix_flags & O_NONBLOCK)
        tin |= 0x0800;
    if (posix_flags & O_CLOEXEC)
        tin |= 0x80000;
    return tin;
}
int posix__flags_from_tin(int tin_flags)
{
    int posix = 0;
    int acc = tin_flags & 3;
    if (acc == 0x0000)
        posix |= O_RDONLY;
    else if (acc == 0x0001)
        posix |= O_WRONLY;
    else if (acc == 0x0002)
        posix |= O_RDWR;
    if (tin_flags & 0x0040)
        posix |= O_CREAT;
    if (tin_flags & 0x0200)
        posix |= O_TRUNC;
    if (tin_flags & 0x0400)
        posix |= O_APPEND;
    if (tin_flags & 0x0800)
        posix |= O_NONBLOCK;
    if (tin_flags & 0x80000)
        posix |= O_CLOEXEC;
    return posix;
}
void posix__stat_from_tin(const struct stat *in_st, struct stat *out_st)
{
    if (!in_st || !out_st)
        return;
    memset(out_st, 0, sizeof(struct stat));
    out_st->st_size = in_st->size ? in_st->size : in_st->st_size;
    out_st->st_mode = in_st->mode ? in_st->mode : in_st->st_mode;
    if (in_st->is_dir)
        out_st->st_mode |= S_IFDIR;
    else if (!(out_st->st_mode & S_IFMT))
        out_st->st_mode |= S_IFREG;
    out_st->st_uid = in_st->uid ? in_st->uid : in_st->st_uid;
    out_st->st_gid = in_st->gid ? in_st->gid : in_st->st_gid;
    out_st->st_mtime = in_st->mtime ? in_st->mtime : in_st->st_mtime;
    out_st->st_atime = out_st->st_mtime;
    out_st->st_ctime = out_st->st_mtime;
    out_st->st_nlink = 1;
    out_st->st_blksize = 1024;
    out_st->st_blocks = (out_st->st_size + 511) / 512;
    out_st->size = (u32)out_st->st_size;
    out_st->is_dir = in_st->is_dir;
    out_st->mode = out_st->st_mode;
    out_st->uid = out_st->st_uid;
    out_st->gid = out_st->st_gid;
    out_st->mtime = (u32)out_st->st_mtime;
}

// end