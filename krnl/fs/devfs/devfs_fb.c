// devfs_fb.c
// last updated: 13/12/2026
#include "devfs_internal.h"
#include "core/task.h"
#include "posix/errno.h"
#include "posix/termios.h"
#include "dlib/string.h"
#include "drivers/video.h"
#include "mm/heap.h"
static u64 fb_calc_bytes(u32 h, u32 pitch)
{
    return (u64)h * (u64)pitch;
}
static int fb_read(struct vfs_node *node, u64 off, u32 sz, u8 *buf)
{
    (void)node;
    if (!buf)
        return -err_inval;
    u64 phys = 0;
    u8 *va = 0;
    u32 w = 0;
    u32 h = 0;
    u32 pitch = 0;
    u32 bpp = 0;
    video__fetch_fb_info(&phys, &va, &w, &h, &pitch, &bpp);
    if (!va || !phys)
        return -err_nxio;
    u64 total = fb_calc_bytes(h, pitch);
    if (off >= total)
        return 0;
    u32 take = sz;
    if ((u64)take > total - off)
        take = (u32)(total - off);
    memcpy(buf, va + off, take);
    return (int)take;
}
static int fb_write(struct vfs_node *node, u64 off, u32 sz, const u8 *buf)
{
    (void)node;
    if (!buf)
        return -err_inval;
    u64 phys = 0;
    u8 *va = 0;
    u32 w = 0;
    u32 h = 0;
    u32 pitch = 0;
    u32 bpp = 0;
    video__fetch_fb_info(&phys, &va, &w, &h, &pitch, &bpp);
    if (!va || !phys)
        return -err_nxio;
    u64 total = fb_calc_bytes(h, pitch);
    if (off >= total)
        return 0;
    u32 take = sz;
    if ((u64)take > total - off)
        take = (u32)(total - off);
    memcpy(va + off, buf, take);
    return (int)take;
}
static void fb_close(struct vfs_node *node)
{
    (void)node;
}
static int fb_ioctl(struct vfs_node *node, u64 req, void *arg)
{
    (void)node;
    u64 phys = 0;
    u8 *va = 0;
    u32 w = 0;
    u32 h = 0;
    u32 pitch = 0;
    u32 bpp = 0;
    video__fetch_fb_info(&phys, &va, &w, &h, &pitch, &bpp);
    if (!phys)
        return -err_nxio;
    if (req == FBIOGET_VSCREENINFO)
    {
        if (!arg)
            return -err_fault;
        struct fb_var_screeninfo *v = (struct fb_var_screeninfo *)arg;
        memset(v, 0, sizeof(*v));
        v->xres_ = w;
        v->yres_ = h;
        v->xres_virtual_ = w;
        v->yres_virtual_ = h;
        v->bits_per_pixel_ = bpp;
        return 0;
    }
    if (req == FBIOGET_FSCREENINFO)
    {
        if (!arg)
            return -err_fault;
        struct fb_fix_screeninfo *f = (struct fb_fix_screeninfo *)arg;
        memset(f, 0, sizeof(*f));
        strcpy(f->id_, "triesta-fb");
        f->smem_start_ = phys;
        f->smem_len_ = (u32)fb_calc_bytes(h, pitch);
        f->line_length_ = pitch;
        return 0;
    }
    return -err_notty;
}
static u64 fb_mmap_phys(struct vfs_node *node, u64 off)
{
    (void)node;
    u64 phys = 0;
    u8 *va = 0;
    u32 w = 0;
    u32 h = 0;
    u32 pitch = 0;
    u32 bpp = 0;
    video__fetch_fb_info(&phys, &va, &w, &h, &pitch, &bpp);
    if (!phys || (phys & 0xFFFULL) != 0)
        return 0;
    u64 total = fb_calc_bytes(h, pitch);
    u64 aligned_total = (total + 4095ULL) & ~4095ULL;
    if ((off & 0xFFFULL) != 0 || off >= aligned_total)
        return 0;
    return phys + off;
}
int devfs__fb_open(int flags, struct vfs_node **out_node)
{
    (void)flags;
    if (!out_node)
        return -err_inval;
    if (cur_task && cur_task->is_ring3_ && cur_task->euid_ != 0)
        return -err_acces;
    u64 phys = 0;
    u8 *va = 0;
    u32 w = 0;
    u32 h = 0;
    u32 pitch = 0;
    u32 bpp = 0;
    video__fetch_fb_info(&phys, &va, &w, &h, &pitch, &bpp);
    struct vfs_node *node = (struct vfs_node *)malloc_kern(sizeof(struct vfs_node));
    if (!node)
        return -err_nomem;
    memset(node, 0, sizeof(struct vfs_node));
    strcpy(node->name_, "fb0");
    node->mode_ = 0020660U;
    node->size_ = phys ? (u32)fb_calc_bytes(h, pitch) : 0U;
    node->read_ = fb_read;
    node->write_ = fb_write;
    node->close_ = fb_close;
    node->ioctl_ = fb_ioctl;
    node->mmap_phys_ = fb_mmap_phys;
    *out_node = node;
    return 0;
}
int devfs__fb_stat(struct stat *out_st)
{
    if (!out_st)
        return -err_inval;
    u64 phys = 0;
    u8 *va = 0;
    u32 w = 0;
    u32 h = 0;
    u32 pitch = 0;
    u32 bpp = 0;
    video__fetch_fb_info(&phys, &va, &w, &h, &pitch, &bpp);
    out_st->is_dir_ = 0;
    out_st->mode_ = 0020660U;
    out_st->size_ = phys ? (u32)fb_calc_bytes(h, pitch) : 0U;
    return 0;
}

// end