// tt.c
// last updated: 07/12/2026
#include "tt.h"
#include "mdos_font.h"
int font__init(u8 *ttf_buf)
{
    (void)ttf_buf;
    mdos_init();
    return 1;
}
int font__draw_char(int x, int y, char c, int sz, u32 color)
{
    (void)sz;
    if (c < 32 || c > 126)
        return 8;
    int w = mdos_widths[(int)c];
    int h = mdos_heights[(int)c];
    const u8 *bmp = mdos_bitmaps[(int)c];
    if (bmp && w > 0 && h > 0)
    {
        int draw_x = x + mdos_x_offs[(int)c];
        int draw_y = y + mdos_y_offs[(int)c];
        extern void video__draw_glyph(int, int, int, int, const u8 *, u32);
        video__draw_glyph(draw_x, draw_y, w, h, bmp, color);
        extern void video__mark_dirty(int, int, int, int);
        video__mark_dirty(draw_x, draw_y, w, h);
    }
    return mdos_advances[(int)c];
}
void font__draw_cell(int x, int y, char c, u32 fg, u32 bg)
{
    extern void video__draw_cell_mono(int, int, int, int, int, int, int, int, const u8 *, u32, u32);
    if (c < 32 || c > 126)
    {
        video__draw_cell_mono(x, y, 9, 16, x, y, 0, 0, 0, fg, bg);
        return;
    }
    int w = mdos_widths[(int)c];
    int h = mdos_heights[(int)c];
    const u8 *bmp = mdos_bitmaps[(int)c];
    int draw_x = x + mdos_x_offs[(int)c];
    int draw_y = y + mdos_y_offs[(int)c];
    video__draw_cell_mono(x, y, 9, 16, draw_x, draw_y, w, h, bmp, fg, bg);
}
void font__draw_string(int x, int y, const char *str, int sz, u32 color)
{
    int curr_x = x;
    while (*str)
    {
        curr_x += font__draw_char(curr_x, y, *str, sz, color);
        str++;
    }
}

// end