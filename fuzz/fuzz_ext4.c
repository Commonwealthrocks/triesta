// fuzz_ext4.c
// last updated: 16/12/2026
#include "fuzz_common.h"
#include "types.h"
#include "posix/errno.h"
#include "fs/vfs.h"
#include "fs/ext4.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
void fuzz__set_disk(u8 *buf, usize sz);
int path__norm_full(const char *path, const char *cwd, char *out, int cap)
{
    (void)cwd;
    if (!path || !out || cap <= 1)
        return -err_inval;
    usize len = strlen(path);
    if ((int)len >= cap)
        return -err_nametoolong;
    memcpy(out, path, len + 1);
    return 0;
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_ext4", size);
    if (size < 2048 || size > (2 * 1024 * 1024))
        return 0;
    u8 *img = (u8 *)malloc(size);
    if (!img)
        return 0;
    memcpy(img, data, size);
    fuzz__set_disk(img, size);
    struct vfs_mount mnt;
    memset(&mnt, 0, sizeof(mnt));
    mnt.drive_ = 0;
    mnt.ops_ = &ext4_fs_ops__;
    if (ext4_fs_ops__.mount_(0, &mnt) == 0)
    {
        struct vfs_dirent ents[32];
        int n = ext4_fs_ops__.readdir_(&mnt, "/", ents, 32);
        struct stat st;
        (void)ext4_fs_ops__.stat_(&mnt, "/", &st);
        for (int i = 0; i < n && i < 8; i++)
        {
            char p[260];
            p[0] = '/';
            strncpy(p + 1, ents[i].name_, 255);
            p[256] = '\0';
            (void)ext4_fs_ops__.lstat_(&mnt, p, &st);
            char lbuf[128];
            (void)ext4_fs_ops__.readlink_(&mnt, p, lbuf, (int)sizeof(lbuf));
            struct vfs_node *node = 0;
            if (ext4_fs_ops__.open_node_(&mnt, p, O_RDONLY, &node) == 0 && node)
            {
                u8 rbuf[512];
                if (node->read_)
                    (void)node->read_(node, 0, sizeof(rbuf), rbuf);
                if (node->close_)
                    node->close_(node);
                free(node);
            }
        }
        (void)ext4_fs_ops__.mkdir_(&mnt, "/fdir");
        struct vfs_node *wn = 0;
        if (ext4_fs_ops__.open_node_(&mnt, "/fdir/f1", O_RDWR | O_CREAT | O_TRUNC, &wn) == 0 && wn)
        {
            static const u8 payload[128] = "fuzz_ext4_write_test";
            if (wn->write_)
                (void)wn->write_(wn, 0, sizeof(payload), payload);
            if (wn->truncate_)
                (void)wn->truncate_(wn, 32);
            if (wn->close_)
                wn->close_(wn);
            free(wn);
        }
        (void)ext4_fs_ops__.symlink_(&mnt, "/fdir/f1", "/fdir/s1");
        (void)ext4_fs_ops__.link_(&mnt, "/fdir/f1", "/fdir/h1");
        (void)ext4_fs_ops__.rename_(&mnt, "/fdir/h1", "/fdir/s1");
        (void)ext4_fs_ops__.unlink_(&mnt, "/fdir/s1");
        (void)ext4_fs_ops__.unlink_(&mnt, "/fdir/f1");
        (void)ext4_fs_ops__.unlink_(&mnt, "/fdir");
        if (ext4_fs_ops__.sync_)
            ext4_fs_ops__.sync_(&mnt);
        ext4_fs_ops__.unmount_(&mnt);
    }
    ext4__invalidate_drive(0);
    fuzz__set_disk(0, 0);
    free(img);
    return 0;
}

// end