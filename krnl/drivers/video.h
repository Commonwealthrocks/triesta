// video.h
// last updated: 25/12/2026
#pragma once
#include "types.h"
#define FB_ADDR (*(volatile u32 *)0x0900)
#define FB_PITCH (*(volatile u16 *)0x0904)
#define FB_BPP (*(volatile u8 *)0x0906)
#define FB_WIDTH (*(volatile u16 *)0x0908)
#define FB_HEIGHT (*(volatile u16 *)0x090A)
static inline int video__fetch_w(void)
{
    u16 w = FB_WIDTH;
    return w > 0 ? (int)w : 1024;
}
static inline int video__fetch_h(void)
{
    u16 h = FB_HEIGHT;
    return h > 0 ? (int)h : 768;
}
#define SCREEN_W (video__fetch_w())
#define SCREEN_H (video__fetch_h())
void put_pixel(int x, int y, u32 color);
void put_pixel_no_dirty(int x, int y, u32 color);
void video__mark_dirty(int x, int y, int w, int h);
void video__draw_glyph(int x, int y, int w, int h, const u8 *bmp, u32 color);
void video__draw_cell_mono(int x, int y, int cell_w, int cell_h, int gx, int gy, int gw, int gh, const u8 *bmp, u32 fg, u32 bg);
void video__draw_cell_bits(int x, int y, int cell_w, int cell_h, int gw, int gh, int scale, const u8 *bits, int row_stride, u32 fg, u32 bg, u8 attr);
void video__set_clip(int x, int y, int w, int h);
void video__reset_clip(void);
void fill_rect(int x, int y, int w, int h, u32 color);
void video__init_pat_cpu(void);
void video__init(void);
bool is_video_active(void);
void video__flush(void);
u8 *video__fetch_backbuf(void);
void video__save_screen(u8 *out_dst);
void video__restore_screen(const u8 *src);
void video__scroll_up(int lines, u32 bg_color);
void video__scroll_region(int top_y, int region_h, int delta_px, u32 bg_color);
void video__fetch_fb_info(u64 *out_phys, u8 **out_va, u32 *out_w, u32 *out_h, u32 *out_pitch, u32 *out_bpp);

// end