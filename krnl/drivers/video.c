// video.c
// last updated: 07/12/2026
#include "drivers/video.h"
#include "core/lock.h"
#include "dlib/string.h"
#include "mm/heap.h"
#include "mm/vmm.h"
static u8 *backbuf__ = 0;
static bool is_video_init__ = false;
static int dirty_min_x__ = 999999;
static int dirty_min_y__ = 999999;
static int dirty_max_x__ = -1;
static int dirty_max_y__ = -1;
static bool is_clip_on__ = false;
static int clip_x1__ = 0;
static int clip_y1__ = 0;
static int clip_x2__ = 0;
static int clip_y2__ = 0;
static u64 cached_fb_addr__ = 0;
static u8 *fb_va__ = 0;
static u16 cached_fb_pitch__ = 0;
static u8 cached_fb_bpp__ = 0;
static int cached_w__ = 1024;
static int cached_h__ = 768;
static int scroll_y__ = 0;
static bool video__ensure_backbuf(void);
static inline int video__phys_y(int y)
{
    int py = y + scroll_y__;
    if (py >= cached_h__)
        py -= cached_h__;
    return py;
}
bool is_video_active(void)
{
    return is_video_init__;
}
u8 *video__fetch_backbuf(void)
{
    if (!video__ensure_backbuf())
        return 0;
    return backbuf__;
}
static void mark_dirty_rect(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    if (x < 0)
    {
        w += x;
        x = 0;
    }
    if (y < 0)
    {
        h += y;
        y = 0;
    }
    if (x >= SCREEN_W || y >= SCREEN_H || w <= 0 || h <= 0)
        return;
    if (x + w > SCREEN_W)
        w = SCREEN_W - x;
    if (y + h > SCREEN_H)
        h = SCREEN_H - y;
    irq_flags_t flags = irq_save();
    if (x < dirty_min_x__)
        dirty_min_x__ = x;
    if (y < dirty_min_y__)
        dirty_min_y__ = y;
    if (x + w - 1 > dirty_max_x__)
        dirty_max_x__ = x + w - 1;
    if (y + h - 1 > dirty_max_y__)
        dirty_max_y__ = y + h - 1;
    irq_restore(flags);
}
static void video__setup_wc(u64 fb_phys_addr)
{
    u32 pat_lo, pat_hi;
    __asm__ __volatile__("rdmsr" : "=a"(pat_lo), "=d"(pat_hi) : "c"(0x277));
    pat_lo = (pat_lo & ~0xFF00U) | (0x01U << 8);
    __asm__ __volatile__("wrmsr" : : "c"(0x277), "a"(pat_lo), "d"(pat_hi));
    if (fb_phys_addr >= 0x100000000ULL)
        return;
    u64 fb = fb_phys_addr;
    u64 fb_end = fb + ((u64)SCREEN_W * SCREEN_H * 4);
    for (u64 addr = fb; addr < fb_end; addr += 0x200000ULL)
    {
        if ((addr >> 32) == 0)
        {
            u64 pd_base = 0x3000 + ((addr >> 30) & 3) * 0x1000;
            u32 pd_idx = (u32)((addr >> 21) & 0x1FF);
            volatile u64 *pd_entry = (volatile u64 *)(pd_base + pd_idx * 8);
            *pd_entry |= (1ULL << 3);
        }
    }
    u64 cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    __asm__ __volatile__("mov %0, %%cr3" : : "r"(cr3));
}
static bool video__ensure_backbuf(void)
{
    if (backbuf__)
        return true;
    if (!is_video_init__ || cached_fb_addr__ == 0 || cached_fb_bpp__ == 0)
        return false;
    backbuf__ = (u8 *)malloc_kern((u64)SCREEN_W * SCREEN_H * 4);
    if (!backbuf__)
        return false;
    int bpp_bytes = cached_fb_bpp__ / 8;
    if (bpp_bytes <= 0)
        bpp_bytes = 4;
    memset(backbuf__, 0, (usize)SCREEN_W * SCREEN_H * bpp_bytes);
    mark_dirty_rect(0, 0, SCREEN_W, SCREEN_H);
    return true;
}
void video__fetch_fb_info(u64 *out_phys, u8 **out_va, u32 *out_w, u32 *out_h, u32 *out_pitch, u32 *out_bpp)
{
    u32 w = (u32)SCREEN_W;
    u32 h = (u32)SCREEN_H;
    u32 bpp = cached_fb_bpp__ ? (u32)cached_fb_bpp__ : (u32)FB_BPP;
    if (bpp == 0)
        bpp = 32;
    u32 pitch = cached_fb_pitch__ ? (u32)cached_fb_pitch__ : (u32)FB_PITCH;
    if (pitch == 0)
        pitch = w * (bpp / 8U);
    if (out_phys)
        *out_phys = is_video_init__ ? cached_fb_addr__ : 0ULL;
    if (out_va)
        *out_va = is_video_init__ ? (fb_va__ ? fb_va__ : (u8 *)cached_fb_addr__) : 0;
    if (out_w)
        *out_w = w;
    if (out_h)
        *out_h = h;
    if (out_pitch)
        *out_pitch = pitch;
    if (out_bpp)
        *out_bpp = bpp;
}
void video__init(void)
{
    u64 fb64 = (*(const volatile u32 *)0x090C == 0x54524945U) ? *(const volatile u64 *)0x0918 : 0ULL;
    cached_fb_addr__ = fb64 ? fb64 : (u64)FB_ADDR;
    cached_fb_pitch__ = FB_PITCH;
    cached_fb_bpp__ = FB_BPP;
    cached_w__ = SCREEN_W;
    cached_h__ = SCREEN_H;
    scroll_y__ = 0;
    if (cached_fb_addr__ == 0 || cached_fb_bpp__ == 0)
    {
        is_video_init__ = false;
        return;
    }
    u64 fb_sz = (u64)cached_h__ * (u64)(cached_fb_pitch__ ? cached_fb_pitch__ : (u16)(cached_w__ * 4));
    if (cached_fb_addr__ >= 0x100000000ULL)
        fb_va__ = (u8 *)vmm__map_wc(cached_fb_addr__, fb_sz);
    else
        fb_va__ = (u8 *)cached_fb_addr__;
    is_video_init__ = (fb_va__ != 0);
    if (is_video_init__)
    {
        video__setup_wc(cached_fb_addr__);
        mark_dirty_rect(0, 0, cached_w__, cached_h__);
    }
}
void video__save_screen(u8 *out_dst)
{
    if (!out_dst || !is_video_init__ || !video__ensure_backbuf())
        return;
    int bpp_bytes = cached_fb_bpp__ / 8;
    if (bpp_bytes <= 0)
        bpp_bytes = 4;
    int row_bytes = cached_w__ * bpp_bytes;
    if (scroll_y__ == 0)
    {
        memcpy(out_dst, backbuf__, (usize)cached_h__ * (usize)row_bytes);
        return;
    }
    int first_rows = cached_h__ - scroll_y__;
    usize first_bytes = (usize)first_rows * (usize)row_bytes;
    usize second_bytes = (usize)scroll_y__ * (usize)row_bytes;
    memcpy(out_dst, backbuf__ + ((usize)scroll_y__ * (usize)row_bytes), first_bytes);
    memcpy(out_dst + first_bytes, backbuf__, second_bytes);
}
void video__restore_screen(const u8 *src)
{
    if (!src || !is_video_init__ || !video__ensure_backbuf())
        return;
    int bpp_bytes = cached_fb_bpp__ / 8;
    if (bpp_bytes <= 0)
        bpp_bytes = 4;
    int row_bytes = cached_w__ * bpp_bytes;
    scroll_y__ = 0;
    memcpy(backbuf__, src, (usize)cached_h__ * (usize)row_bytes);
    mark_dirty_rect(0, 0, cached_w__, cached_h__);
}
void video__flush(void)
{
    if (!is_video_init__ || !backbuf__)
        return;
    if (dirty_max_x__ < 0)
        return;
    irq_flags_t flags = irq_save();
    int min_x = dirty_min_x__;
    int min_y = dirty_min_y__;
    int max_x = dirty_max_x__;
    int max_y = dirty_max_y__;
    dirty_min_x__ = 999999;
    dirty_min_y__ = 999999;
    dirty_max_x__ = -1;
    dirty_max_y__ = -1;
    irq_restore(flags);
    if (min_x < 0)
        min_x = 0;
    if (min_y < 0)
        min_y = 0;
    if (min_x >= cached_w__)
        min_x = cached_w__ - 1;
    if (min_y >= cached_h__)
        min_y = cached_h__ - 1;
    if (max_x >= cached_w__)
        max_x = cached_w__ - 1;
    if (max_y >= cached_h__)
        max_y = cached_h__ - 1;
    if (min_x > max_x || min_y > max_y)
        return;
    int w = max_x - min_x + 1;
    int h = max_y - min_y + 1;
    if (w <= 0 || h <= 0)
        return;
    u8 *fb = fb_va__ ? fb_va__ : (u8 *)cached_fb_addr__;
    int bpp_bytes = cached_fb_bpp__ / 8;
    int row_bytes = cached_w__ * bpp_bytes;
    int max_fb_bytes = cached_w__ * cached_h__ * bpp_bytes;
    int max_dst_bytes = cached_h__ * (cached_fb_pitch__ ? (int)cached_fb_pitch__ : row_bytes);
    if (min_x == 0 && max_x == cached_w__ - 1 && cached_fb_pitch__ == row_bytes)
    {
        int py = video__phys_y(min_y);
        int first_rows = cached_h__ - py;
        if (first_rows > h)
            first_rows = h;
        int first_bytes = first_rows * row_bytes;
        int dst_off = min_y * row_bytes;
        int src_off = py * row_bytes;
        if (dst_off + first_bytes <= max_fb_bytes &&
            ((u64)fb >= 0x100000000ULL || (u64)(fb + dst_off + first_bytes) <= 0x100000000ULL))
            memcpy(fb + dst_off, backbuf__ + src_off, (usize)first_bytes);
        int rem_rows = h - first_rows;
        if (rem_rows > 0)
        {
            int rem_bytes = rem_rows * row_bytes;
            int rem_dst = (min_y + first_rows) * row_bytes;
            if (rem_dst + rem_bytes <= max_fb_bytes &&
                ((u64)fb >= 0x100000000ULL || (u64)(fb + rem_dst + rem_bytes) <= 0x100000000ULL))
                memcpy(fb + rem_dst, backbuf__, (usize)rem_bytes);
        }
    }
    else
    {
        int copy_bytes = w * bpp_bytes;
        for (int y = min_y; y <= max_y; y++)
        {
            int py = video__phys_y(y);
            int src_off = (py * row_bytes) + (min_x * bpp_bytes);
            int dst_off = (y * cached_fb_pitch__) + (min_x * bpp_bytes);
            if (dst_off + copy_bytes <= max_dst_bytes && src_off + copy_bytes <= max_fb_bytes)
                memcpy(fb + dst_off, backbuf__ + src_off, (usize)copy_bytes);
        }
    }
}
void put_pixel(int x, int y, u32 color)
{
    if (!is_video_init__ || !video__ensure_backbuf())
        return;
    if (x < 0 || x >= cached_w__ || y < 0 || y >= cached_h__)
        return;
    int bpp_bytes = cached_fb_bpp__ / 8;
    int off = (video__phys_y(y) * cached_w__ * bpp_bytes) + (x * bpp_bytes);
    backbuf__[off] = (u8)(color & 0xFF);
    backbuf__[off + 1] = (u8)((color >> 8) & 0xFF);
    backbuf__[off + 2] = (u8)((color >> 16) & 0xFF);
    if (cached_fb_bpp__ == 32)
        backbuf__[off + 3] = (u8)((color >> 24) & 0xFF);
    mark_dirty_rect(x, y, 1, 1);
}
void put_pixel_no_dirty(int x, int y, u32 color)
{
    if (!is_video_init__ || !video__ensure_backbuf())
        return;
    if (x < 0 || x >= cached_w__ || y < 0 || y >= cached_h__)
        return;
    int bpp_bytes = cached_fb_bpp__ / 8;
    int off = (video__phys_y(y) * cached_w__ * bpp_bytes) + (x * bpp_bytes);
    backbuf__[off] = (u8)(color & 0xFF);
    backbuf__[off + 1] = (u8)((color >> 8) & 0xFF);
    backbuf__[off + 2] = (u8)((color >> 16) & 0xFF);
    if (cached_fb_bpp__ == 32)
        backbuf__[off + 3] = (u8)((color >> 24) & 0xFF);
}
void video__mark_dirty(int x, int y, int w, int h)
{
    mark_dirty_rect(x, y, w, h);
}
void video__draw_glyph(int x, int y, int w, int h, const u8 *bmp, u32 color)
{
    if (!is_video_init__ || !video__ensure_backbuf())
        return;
    int start_x = x < 0 ? 0 : x;
    int start_y = y < 0 ? 0 : y;
    int end_x = x + w;
    int end_y = y + h;
    if (end_x > SCREEN_W)
        end_x = SCREEN_W;
    if (end_y > SCREEN_H)
        end_y = SCREEN_H;
    if (is_clip_on__)
    {
        if (start_x < clip_x1__)
            start_x = clip_x1__;
        if (start_y < clip_y1__)
            start_y = clip_y1__;
        if (end_x > clip_x2__)
            end_x = clip_x2__;
        if (end_y > clip_y2__)
            end_y = clip_y2__;
    }
    if (start_x >= end_x || start_y >= end_y)
        return;
    int bpp_bytes = cached_fb_bpp__ / 8;
    int row_bytes = cached_w__ * bpp_bytes;
    u8 r = (u8)(color & 0xFF);
    u8 g = (u8)((color >> 8) & 0xFF);
    u8 b = (u8)((color >> 16) & 0xFF);
    int bmp_off_y = start_y - y;
    int bmp_off_x = start_x - x;
    for (int cy = start_y; cy < end_y; cy++)
    {
        int dst_off = (video__phys_y(cy) * row_bytes) + (start_x * bpp_bytes);
        int src_off = ((bmp_off_y + (cy - start_y)) * w) + bmp_off_x;
        for (int cx = start_x; cx < end_x; cx++)
        {
            u32 alpha = bmp[src_off];
            if (alpha == 255)
            {
                backbuf__[dst_off] = r;
                backbuf__[dst_off + 1] = g;
                backbuf__[dst_off + 2] = b;
            }
            else if (alpha > 0)
            {
                u32 inv_alpha = 255 - alpha;
                u32 bg_r = backbuf__[dst_off];
                u32 bg_g = backbuf__[dst_off + 1];
                u32 bg_b = backbuf__[dst_off + 2];
                backbuf__[dst_off] = (u8)((r * alpha + bg_r * inv_alpha) / 255);
                backbuf__[dst_off + 1] = (u8)((g * alpha + bg_g * inv_alpha) / 255);
                backbuf__[dst_off + 2] = (u8)((b * alpha + bg_b * inv_alpha) / 255);
            }
            dst_off += bpp_bytes;
            src_off++;
        }
    }
}
void video__draw_cell_mono(int x, int y, int cell_w, int cell_h, int gx, int gy, int gw, int gh, const u8 *bmp, u32 fg, u32 bg)
{
    if (!is_video_init__ || !video__ensure_backbuf())
        return;
    if (x < 0 || y < 0 || x + cell_w > cached_w__ || y + cell_h > cached_h__ || cached_fb_bpp__ != 32 || is_clip_on__)
    {
        fill_rect(x, y, cell_w, cell_h, bg);
        if (bmp && gw > 0 && gh > 0)
        {
            video__draw_glyph(gx, gy, gw, gh, bmp, fg);
            mark_dirty_rect(x, y, cell_w, cell_h);
        }
        return;
    }
    int row_bytes = cached_w__ * 4;
    int gx_rel = gx - x;
    int gy_rel = gy - y;
    for (int ry = 0; ry < cell_h; ry++)
    {
        u32 *dst = (u32 *)(backbuf__ + (video__phys_y(y + ry) * row_bytes) + (x * 4));
        int by = ry - gy_rel;
        if (bmp && by >= 0 && by < gh)
        {
            const u8 *src = bmp + (by * gw);
            for (int rx = 0; rx < cell_w; rx++)
            {
                int bx = rx - gx_rel;
                dst[rx] = (bx >= 0 && bx < gw && src[bx] >= 128) ? fg : bg;
            }
        }
        else
        {
            for (int rx = 0; rx < cell_w; rx++)
                dst[rx] = bg;
        }
    }
    mark_dirty_rect(x, y, cell_w, cell_h);
}
void video__set_clip(int x, int y, int w, int h)
{
    is_clip_on__ = true;
    clip_x1__ = x < 0 ? 0 : x;
    clip_y1__ = y < 0 ? 0 : y;
    clip_x2__ = x + w;
    clip_y2__ = y + h;
    if (clip_x2__ > SCREEN_W)
        clip_x2__ = SCREEN_W;
    if (clip_y2__ > SCREEN_H)
        clip_y2__ = SCREEN_H;
}
void video__reset_clip(void)
{
    is_clip_on__ = false;
}
void fill_rect(int rx, int ry, int rw, int rh, u32 color)
{
    if (!is_video_init__ || !video__ensure_backbuf())
        return;
    int start_x = rx < 0 ? 0 : rx;
    int start_y = ry < 0 ? 0 : ry;
    int end_x = rx + rw;
    int end_y = ry + rh;
    if (end_x > SCREEN_W)
        end_x = SCREEN_W;
    if (end_y > SCREEN_H)
        end_y = SCREEN_H;
    if (is_clip_on__)
    {
        if (start_x < clip_x1__)
            start_x = clip_x1__;
        if (start_y < clip_y1__)
            start_y = clip_y1__;
        if (end_x > clip_x2__)
            end_x = clip_x2__;
        if (end_y > clip_y2__)
            end_y = clip_y2__;
    }
    if (start_x >= end_x || start_y >= end_y)
        return;
    if (start_x == 0 && start_y == 0 && end_x == cached_w__ && end_y == cached_h__)
        scroll_y__ = 0;
    int bpp_bytes = cached_fb_bpp__ / 8;
    int row_bytes = cached_w__ * bpp_bytes;
    int span = end_x - start_x;
    u8 r = (u8)(color & 0xFF);
    u8 g = (u8)((color >> 8) & 0xFF);
    u8 b = (u8)((color >> 16) & 0xFF);
    u8 a = (u8)((color >> 24) & 0xFF);
    if (cached_fb_bpp__ == 32)
    {
        u32 pixel = r | ((u32)g << 8) | ((u32)b << 16) | ((u32)a << 24);
        for (int y = start_y; y < end_y; y++)
        {
            u32 *row = (u32 *)(backbuf__ + (video__phys_y(y) * row_bytes) + (start_x * 4));
            for (int x = 0; x < span; x++)
                row[x] = pixel;
        }
    }
    else
    {
        for (int y = start_y; y < end_y; y++)
        {
            int off = (video__phys_y(y) * row_bytes) + (start_x * bpp_bytes);
            for (int x = 0; x < span; x++)
            {
                backbuf__[off++] = r;
                backbuf__[off++] = g;
                backbuf__[off++] = b;
            }
        }
    }
    mark_dirty_rect(start_x, start_y, span, end_y - start_y);
}
void video__scroll_up(int lines, u32 bg_color)
{
    if (!is_video_init__ || !video__ensure_backbuf())
        return;
    if (lines <= 0)
        return;
    if (lines >= cached_h__)
    {
        scroll_y__ = 0;
        fill_rect(0, 0, cached_w__, cached_h__, bg_color);
        return;
    }
    scroll_y__ += lines;
    if (scroll_y__ >= cached_h__)
        scroll_y__ %= cached_h__;
    fill_rect(0, cached_h__ - lines, cached_w__, lines, bg_color);
    mark_dirty_rect(0, 0, cached_w__, cached_h__);
}

// end