// tt.c
// last updated: 26/12/2026
#include "tt.h"
#include "mdos_font.h"
#include "psf.h"
#include "vga_font.h"
#include "dlib/string.h"
#include "drivers/video.h"
#include "fs/vfs.h"
#include "mm/heap.h"
enum font_kind
{
    FONT_KIND_VGA = 0,
    FONT_KIND_MDOS = 1,
    FONT_KIND_PSF = 2
};
static enum font_kind active_kind__ = FONT_KIND_VGA;
static struct psf_font psf_active__;
static char active_name__[64] = "vga";
static bool is_auto_font__ = false;
static int scale_mode__ = 0;
static int eff_scale__ = 1;
static int pad_x_mode__ = -1;
static int compute_auto_scale(int base_w, int base_h)
{
    int sw = SCREEN_W;
    int sh = SCREEN_H;
    if (base_w <= 0)
        base_w = 8;
    if (base_h <= 0)
        base_h = 16;
    if (sw >= 3600 && sh >= 2000 && base_h <= 18)
        return 3;
    if (sw >= 2000 && sh >= 1200 && base_h <= 20)
        return 2;
    return 1;
}
static void refresh_eff_scale(void)
{
    if (scale_mode__ >= 1 && scale_mode__ <= 3)
        eff_scale__ = scale_mode__;
    else
        eff_scale__ = compute_auto_scale(font__base_w(), font__base_h());
}
static bool is_box_or_block_cp(u32 cp)
{
    return (cp >= 0x2500U && cp <= 0x259FU);
}
static u32 dim_rgb(u32 c)
{
    u32 r = (((c >> 16) & 0xFFU) * 165U) >> 8;
    u32 g = (((c >> 8) & 0xFFU) * 165U) >> 8;
    u32 b = ((c & 0xFFU) * 165U) >> 8;
    return (r << 16) | (g << 8) | b;
}
int font__init(u8 *ttf_buf)
{
    (void)ttf_buf;
    mdos_init();
    active_kind__ = FONT_KIND_VGA;
    strcpy(active_name__, "vga");
    is_auto_font__ = false;
    scale_mode__ = 0;
    pad_x_mode__ = -1;
    refresh_eff_scale();
    return 1;
}
bool font__load_psf_mem(const u8 *data, usize len, const char *name)
{
    if (!psf__load_mem(&psf_active__, data, len))
        return false;
    active_kind__ = FONT_KIND_PSF;
    if (name && name[0])
    {
        strncpy(active_name__, name, sizeof(active_name__) - 1);
        active_name__[sizeof(active_name__) - 1] = '\0';
    }
    else
    {
        strcpy(active_name__, "psf");
    }
    refresh_eff_scale();
    return true;
}
static bool try_load_psf_path(const char *path, const char *label)
{
    struct vfs_node *node = vfs__open_node_abs(path, 0);
    if (!node)
        return false;
    u32 sz = node->size_;
    if (sz < 4 || sz > 524288U)
    {
        vfs__rel_node(node);
        return false;
    }
    u8 *buf = (u8 *)malloc_kern((usize)sz);
    if (!buf)
    {
        vfs__rel_node(node);
        return false;
    }
    int n = vfs__node_pread(node, 0, buf, (int)sz);
    vfs__rel_node(node);
    bool is_ok = (n == (int)sz) && font__load_psf_mem(buf, (usize)sz, label);
    mfree_kern(buf);
    return is_ok;
}
static bool load_named_psf(const char *name_or_path)
{
    if (name_or_path[0] == '/')
        return try_load_psf_path(name_or_path, name_or_path);
    char full[192];
    strcpy(full, "/System/Fonts/");
    usize plen = strlen(full);
    usize nlen = strlen(name_or_path);
    if (plen + nlen + 6 < sizeof(full))
    {
        strcpy(full + plen, name_or_path);
        if (try_load_psf_path(full, name_or_path))
            return true;
        strcpy(full + plen + nlen, ".psf");
        if (try_load_psf_path(full, name_or_path))
            return true;
        strcpy(full + plen + nlen, ".psfu");
        if (try_load_psf_path(full, name_or_path))
            return true;
    }
    return false;
}
static bool load_auto_font(void)
{
    int sw = SCREEN_W;
    int sh = SCREEN_H;
    const char *cands[4];
    int n = 0;
    if (sw >= 3600 && sh >= 2000)
    {
        cands[n++] = "spleen-32x64.psfu";
        cands[n++] = "spleen-16x32.psfu";
    }
    else if (sw >= 2400 && sh >= 1350)
    {
        cands[n++] = "spleen-16x32.psfu";
        cands[n++] = "spleen-12x24.psfu";
    }
    else if (sw >= 1600 && sh >= 900)
    {
        cands[n++] = "spleen-12x24.psfu";
        cands[n++] = "spleen-8x16.psfu";
    }
    else
    {
        cands[n++] = "spleen-8x16.psfu";
        cands[n++] = "triesta-8x16.psf";
    }
    for (int i = 0; i < n; i++)
    {
        if (load_named_psf(cands[i]))
        {
            is_auto_font__ = true;
            return true;
        }
    }
    active_kind__ = FONT_KIND_VGA;
    strcpy(active_name__, "vga");
    is_auto_font__ = true;
    refresh_eff_scale();
    return true;
}
bool font__load_file(const char *name_or_path)
{
    if (!name_or_path || !name_or_path[0])
        return false;
    if (strcmp(name_or_path, "auto") == 0)
        return load_auto_font();
    if (strcmp(name_or_path, "vga") == 0 || strcmp(name_or_path, "default") == 0)
    {
        active_kind__ = FONT_KIND_VGA;
        strcpy(active_name__, "vga");
        is_auto_font__ = false;
        refresh_eff_scale();
        return true;
    }
    if (strcmp(name_or_path, "mdos") == 0)
    {
        active_kind__ = FONT_KIND_MDOS;
        strcpy(active_name__, "mdos");
        is_auto_font__ = false;
        refresh_eff_scale();
        return true;
    }
    if (load_named_psf(name_or_path))
    {
        is_auto_font__ = false;
        return true;
    }
    return false;
}
void font__set_scale(int scale)
{
    if (scale < 0)
        scale = 0;
    if (scale > 3)
        scale = 3;
    scale_mode__ = scale;
    refresh_eff_scale();
}
void font__set_pad_x(int pad_x)
{
    if (pad_x < 0)
    {
        pad_x_mode__ = -1;
        return;
    }
    if (pad_x > 2)
        pad_x = 2;
    pad_x_mode__ = pad_x;
}
int font__scale(void)
{
    return eff_scale__;
}
int font__scale_mode(void)
{
    return scale_mode__;
}
int font__pad_x_mode(void)
{
    return pad_x_mode__;
}
int font__pad_x(void)
{
    if (pad_x_mode__ >= 0)
        return pad_x_mode__;
    if (active_kind__ == FONT_KIND_MDOS)
        return 0;
    return (font__base_w() <= 8) ? 1 : 0;
}
bool font__is_auto(void)
{
    return is_auto_font__;
}
int font__base_w(void)
{
    if (active_kind__ == FONT_KIND_PSF && psf_active__.is_loaded_)
        return (int)psf_active__.width_;
    if (active_kind__ == FONT_KIND_MDOS)
        return 9;
    return VGA_FONT_W;
}
int font__base_h(void)
{
    if (active_kind__ == FONT_KIND_PSF && psf_active__.is_loaded_)
        return (int)psf_active__.height_;
    if (active_kind__ == FONT_KIND_MDOS)
        return 16;
    return VGA_FONT_H;
}
int font__cell_w(void)
{
    int bw = font__base_w();
    int px = (active_kind__ == FONT_KIND_MDOS) ? 0 : font__pad_x();
    return (bw + px) * eff_scale__;
}
int font__cell_h(void)
{
    return font__base_h() * eff_scale__;
}
const char *font__active_name(void)
{
    return active_name__;
}
void font__draw_cell_cp(int x, int y, u32 cp, u32 fg, u32 bg, u8 attr)
{
    int cw = font__cell_w();
    int ch = font__cell_h();
    int sc = eff_scale__;
    if ((attr & FONT_ATTR_DIM) != 0)
        fg = dim_rgb(fg);
    if (active_kind__ == FONT_KIND_MDOS)
    {
        char c = (cp >= 32U && cp <= 126U) ? (char)cp : ' ';
        if (sc == 1 && (attr & (FONT_ATTR_BOLD | FONT_ATTR_UNDERLINE)) == 0)
        {
            int w = mdos_widths[(int)c];
            int h = mdos_heights[(int)c];
            const u8 *bmp = mdos_bitmaps[(int)c];
            int dx = x + mdos_x_offs[(int)c];
            int dy = y + mdos_y_offs[(int)c];
            video__draw_cell_mono(x, y, 9, 16, dx, dy, w, h, bmp, fg, bg);
            return;
        }
        u8 rows[32];
        memset(rows, 0, sizeof(rows));
        int mw = mdos_widths[(int)c];
        int mh = mdos_heights[(int)c];
        const u8 *bmp = mdos_bitmaps[(int)c];
        int ox = mdos_x_offs[(int)c];
        int oy = mdos_y_offs[(int)c];
        if (bmp && mw > 0 && mh > 0)
        {
            for (int ry = 0; ry < mh; ry++)
            {
                int dy = oy + ry;
                if (dy < 0 || dy >= 16)
                    continue;
                for (int rx = 0; rx < mw; rx++)
                {
                    int dx = ox + rx;
                    if (dx < 0 || dx >= 9)
                        continue;
                    if (bmp[ry * mw + rx] >= 128)
                        rows[dy * 2 + (dx >> 3)] |= (u8)(0x80U >> (dx & 7));
                }
            }
        }
        video__draw_cell_bits(x, y, cw, ch, 9, 16, sc, rows, 2, fg, bg, attr);
        return;
    }
    if (active_kind__ == FONT_KIND_PSF && psf_active__.is_loaded_)
    {
        const u8 *bits = psf__glyph_bits(&psf_active__, cp);
        u8 eff_attr = attr;
        if (is_box_or_block_cp(cp))
            eff_attr |= FONT_ATTR_EXTEND9;
        video__draw_cell_bits(x, y, cw, ch, (int)psf_active__.width_, (int)psf_active__.height_, sc, bits, (int)psf_active__.stride_, fg, bg, eff_attr);
        return;
    }
    int idx = vga__lookup_cp(cp);
    u8 eff_attr = attr;
    if (is_box_or_block_cp(cp))
        eff_attr |= FONT_ATTR_EXTEND9;
    video__draw_cell_bits(x, y, cw, ch, VGA_FONT_W, VGA_FONT_H, sc, vga_font_bits__[idx], 1, fg, bg, eff_attr);
}
void font__draw_cell(int x, int y, char c, u32 fg, u32 bg)
{
    font__draw_cell_cp(x, y, (u32)(u8)c, fg, bg, 0);
}
int font__draw_char(int x, int y, char c, int sz, u32 color)
{
    (void)sz;
    font__draw_cell_cp(x, y, (u32)(u8)c, color, 0x00000000U, 0);
    return font__cell_w();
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