// statvfs.c
// last updated: 26/12/2026
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <triesta/proc.h>
#include <triesta/raw.h>
#include <triesta_types.h>
#include "unistd/unistd_internal.h"
struct sv_open_req
{
    usize size_;
    u32 dir_;
    const char *path_;
    usize path_len_;
    u32 flags_;
    u32 rights_;
    u32 mode_;
    u32 *out_h_;
};
struct sv_statvfs_data
{
    usize size_;
    u64 bsize_;
    u64 blocks_;
    u64 bfree_;
    u64 inodes_;
    u64 ifree_;
    u64 bavail_;
    u64 flags_;
    u64 fsid_;
};
static void sv_fill_basic(struct statvfs *buf, unsigned long fsid)
{
    buf->f_bsize = 4096UL;
    buf->f_frsize = 4096UL;
    buf->f_blocks = 0UL;
    buf->f_bfree = 0UL;
    buf->f_bavail = 0UL;
    buf->f_files = 0UL;
    buf->f_ffree = 0UL;
    buf->f_favail = 0UL;
    buf->f_fsid = fsid ? fsid : 0x54524945UL;
    buf->f_flag = 0UL;
    buf->f_namemax = 255UL;
}
int statvfs(const char *path, struct statvfs *buf)
{
    if (!path || !buf)
    {
        errno = EFAULT;
        return -1;
    }
    struct stat st;
    if (stat(path, &st) != 0)
        return -1;
    memset(buf, 0, sizeof(*buf));
    sv_fill_basic(buf, (unsigned long)st.st_dev);
    struct tin_startinfo si;
    si.size_ = sizeof(si);
    if (tin_raw_call1(SYS_TIN_STARTINFO, (i64)&si) != 0 || si.slots_[4] == 0)
        return 0;
    char *rp = realpath(path, NULL);
    if (!rp || rp[0] != '/')
    {
        free(rp);
        return -1;
    }
    u32 h = 0;
    struct sv_open_req oreq;
    oreq.size_ = sizeof(oreq);
    oreq.dir_ = si.slots_[4];
    oreq.path_ = rp;
    oreq.path_len_ = strlen(rp);
    oreq.flags_ = (1U << 7);
    oreq.rights_ = (1U << 3);
    oreq.mode_ = 0;
    oreq.out_h_ = &h;
    i64 orc = tin_raw_call1(SYS_TIN_FS_OPEN, (i64)&oreq);
    free(rp);
    if (orc < 0 || h == 0)
    {
        if (orc < 0)
        {
            errno = (int)(-orc);
            return -1;
        }
        return 0;
    }
    struct sv_statvfs_data sv;
    memset(&sv, 0, sizeof(sv));
    sv.size_ = sizeof(sv);
    i64 src = tin_raw_call2(SYS_TIN_FS_STATVFS, (i64)h, (i64)&sv);
    tin_raw_call1(SYS_TIN_HANDLE_CLOSE, (i64)h);
    if (src < 0)
    {
        errno = (int)(-src);
        return -1;
    }
    if (sv.bsize_ > 0)
    {
        buf->f_bsize = (unsigned long)sv.bsize_;
        buf->f_frsize = (unsigned long)sv.bsize_;
        buf->f_blocks = (fsblkcnt_t)sv.blocks_;
        buf->f_bfree = (fsblkcnt_t)sv.bfree_;
        buf->f_bavail = (fsblkcnt_t)sv.bavail_;
        buf->f_files = (fsfilcnt_t)sv.inodes_;
        buf->f_ffree = (fsfilcnt_t)sv.ifree_;
        buf->f_favail = (fsfilcnt_t)sv.ifree_;
        buf->f_flag = (unsigned long)sv.flags_;
        if (sv.fsid_)
            buf->f_fsid = (unsigned long)sv.fsid_;
    }
    return 0;
}
int fstatvfs(int fd, struct statvfs *buf)
{
    if (!buf)
    {
        errno = EFAULT;
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0)
        return -1;
    char pbuf[4096];
    if (__fd_fetch_path(fd, pbuf, sizeof(pbuf)))
    {
        if (statvfs(pbuf, buf) == 0)
            return 0;
    }
    memset(buf, 0, sizeof(*buf));
    sv_fill_basic(buf, (unsigned long)st.st_dev);
    return 0;
}

// end