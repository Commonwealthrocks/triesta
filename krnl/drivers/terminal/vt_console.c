// vt_console.c
// last updated: 26/12/2026
#include "terminal_internal.h"
#include "drivers/keyboard.h"
#include "drivers/video.h"
#include "drivers/pty.h"
#include "core/lock.h"
#include "dlib/ini.h"
#include "dlib/string.h"
#include "fonts/tt.h"
#include "fs/vfs.h"
#include "mm/heap.h"
#define VT_DEFAULT_SB_LINES 512
#define VT_MIN_SB_LINES 128
#define VT_MAX_SB_LINES 2048
#define VT_MAX_COLS 320
#define INPUT_BUF_SIZE 256
enum vt_cursor_style
{
    VT_CUR_UNDERLINE = 0,
    VT_CUR_BLOCK = 1,
    VT_CUR_BAR = 2
};
struct vt_theme
{
    const char *name_;
    u32 fg_;
    u32 bg_;
    u32 cursor_;
    u32 ansi_[16];
};
struct vt_cell
{
    u32 cp_;
    u32 fg_;
    u32 bg_;
    u8 attr_;
    u8 is_def_fg_;
    u8 is_def_bg_;
    u8 pad_;
};
struct vt_state
{
    struct vt_cell *cells_;
    int sb_lines_;
    int sb_cols_;
    int sb_head_;
    int sb_hist_;
    int sb_view_;
    int col_;
    int row_;
    int saved_col_;
    int saved_row_;
    int scroll_top_;
    int scroll_bot_;
    u32 cur_fg_;
    u32 cur_bg_;
    bool is_def_fg_;
    bool is_def_bg_;
    bool is_rev_;
    bool is_bold_;
    bool is_dim_;
    bool is_underline_;
    bool is_cursor_hidden_;
    bool is_wrap_pend_;
    u32 utf8_cp_;
    u8 utf8_rem_;
    u32 last_cp_;
    bool is_alt_;
    struct vt_cell *alt_save_;
    int alt_rows_;
    int alt_cols_;
    int alt_col_;
    int alt_row_;
    int alt_saved_col_;
    int alt_saved_row_;
    u32 alt_fg_;
    u32 alt_bg_;
    bool alt_def_fg_;
    bool alt_def_bg_;
    bool alt_rev_;
    bool alt_bold_;
    bool alt_dim_;
    bool alt_ul_;
    bool alt_hidden_;
    bool alt_wrap_;
    bool is_init_;
};
static const struct vt_theme vt_themes__[] = {
    {"default",
     0x00E6EDF3U,
     0x000D1117U,
     0x0058A6FFU,
     {0x000D1117U, 0x00F85149U, 0x003FB950U, 0x00D29922U,
      0x0058A6FFU, 0x00BC8CFFU, 0x0039C5CFU, 0x00C9D1D9U,
      0x006E7681U, 0x00FF7B72U, 0x0056D364U, 0x00E3B341U,
      0x0079C0FFU, 0x00D2A8FFU, 0x0056D4DDU, 0x00FFFFFFU}},
    {"linux",
     0x00AAAAAAU,
     0x00000000U,
     0x00FFFFFFU,
     {0x00000000U, 0x00AA0000U, 0x0000AA00U, 0x00AA5500U,
      0x000000AAU, 0x00AA00AAU, 0x0000AAAAU, 0x00AAAAAAU,
      0x00555555U, 0x00FF5555U, 0x0055FF55U, 0x00FFFF55U,
      0x005555FFU, 0x00FF55FFU, 0x0055FFFFU, 0x00FFFFFFU}},
    {"solarized",
     0x00839496U,
     0x00002B36U,
     0x0093A1A1U,
     {0x00073642U, 0x00DC322FU, 0x00859900U, 0x00B58900U,
      0x00268BD2U, 0x00D33682U, 0x002AA198U, 0x00EEE8D5U,
      0x00586E75U, 0x00CB4B16U, 0x0093A1A1U, 0x00657B83U,
      0x00839496U, 0x006C71C4U, 0x0093A1A1U, 0x00FDF6E3U}},
    {"amber",
     0x00FFB000U,
     0x000B0700U,
     0x00FFD055U,
     {0x000B0700U, 0x00CC6600U, 0x00DD9900U, 0x00FFB000U,
      0x00CC8800U, 0x00E09020U, 0x00EEAA22U, 0x00FFB822U,
      0x00775000U, 0x00FF8822U, 0x00FFBB33U, 0x00FFDD66U,
      0x00FFAA22U, 0x00FFCC44U, 0x00FFDD55U, 0x00FFE899U}},
    {"green",
     0x0033FF66U,
     0x00000B02U,
     0x0066FF99U,
     {0x00000B02U, 0x0022AA44U, 0x0033DD55U, 0x0055EE66U,
      0x0022BB55U, 0x0033CC66U, 0x0044EE77U, 0x0033FF66U,
      0x00186630U, 0x0044DD66U, 0x0055FF77U, 0x0088FF99U,
      0x0044EE77U, 0x0066FF88U, 0x0077FFAAU, 0x00BBFFCCU}}};
static smp_spinlock_t term_lock__ = SMP_SPINLOCK_INIT;
static struct vt_state vts__[VT_COUNT];
static int active_vt__ = 0;
static char theme_name__[24] = "default";
static u32 pal_fg__ = 0x00E6EDF3U;
static u32 pal_bg__ = 0x000D1117U;
static u32 pal_cursor__ = 0x0058A6FFU;
static u32 pal_ansi__[16] = {
    0x000D1117U, 0x00F85149U, 0x003FB950U, 0x00D29922U,
    0x0058A6FFU, 0x00BC8CFFU, 0x0039C5CFU, 0x00C9D1D9U,
    0x006E7681U, 0x00FF7B72U, 0x0056D364U, 0x00E3B341U,
    0x0079C0FFU, 0x00D2A8FFU, 0x0056D4DDU, 0x00FFFFFFU};
static enum vt_cursor_style cursor_style__ = VT_CUR_UNDERLINE;
static int vt_pad_px__ = 4;
static int vt_cfg_sb_lines__ = VT_DEFAULT_SB_LINES;
static char input_buf__[INPUT_BUF_SIZE];
static int input_pos__ = 0;
static int prompt_end_col__ = 0;
int term__cell_w(void)
{
    int cw = font__cell_w();
    return cw > 0 ? cw : 9;
}
int term__cell_h(void)
{
    int ch = font__cell_h();
    return ch > 0 ? ch : 16;
}
int term__cols(void)
{
    int cw = term__cell_w();
    int avail = SCREEN_W - vt_pad_px__ * 2;
    if (avail < cw)
        avail = SCREEN_W;
    int c = avail / cw;
    if (c < 20)
        c = 20;
    if (c > VT_MAX_COLS)
        c = VT_MAX_COLS;
    return c;
}
int term__rows(void)
{
    int ch = term__cell_h();
    int avail = SCREEN_H - vt_pad_px__ * 2;
    if (avail < ch)
        avail = SCREEN_H;
    int r = avail / ch;
    if (r < 8)
        r = 8;
    if (r > vt_cfg_sb_lines__ - 1)
        r = vt_cfg_sb_lines__ - 1;
    return r;
}
static int vt_org_x__(void)
{
    int used = term__cols() * term__cell_w();
    int rem = SCREEN_W - used;
    return (rem > 0) ? (rem / 2) : 0;
}
static int vt_org_y__(void)
{
    int used = term__rows() * term__cell_h();
    int rem = SCREEN_H - used;
    return (rem > 0) ? (rem / 2) : 0;
}
static u32 vt_eff_fg__(const struct vt_state *vt)
{
    u32 fg = vt->is_def_fg_ ? pal_fg__ : vt->cur_fg_;
    u32 bg = vt->is_def_bg_ ? pal_bg__ : vt->cur_bg_;
    return vt->is_rev_ ? bg : fg;
}
static u32 vt_eff_bg__(const struct vt_state *vt)
{
    u32 fg = vt->is_def_fg_ ? pal_fg__ : vt->cur_fg_;
    u32 bg = vt->is_def_bg_ ? pal_bg__ : vt->cur_bg_;
    return vt->is_rev_ ? fg : bg;
}
static u32 vt_cell_fg__(const struct vt_cell *cell)
{
    return cell->is_def_fg_ ? pal_fg__ : cell->fg_;
}
static u32 vt_cell_bg__(const struct vt_cell *cell)
{
    return cell->is_def_bg_ ? pal_bg__ : cell->bg_;
}
static u8 vt_cur_attr__(const struct vt_state *vt)
{
    u8 a = 0;
    if (vt->is_bold_)
        a |= FONT_ATTR_BOLD;
    if (vt->is_underline_)
        a |= FONT_ATTR_UNDERLINE;
    if (vt->is_dim_)
        a |= FONT_ATTR_DIM;
    return a;
}
static int vt_row_slot__(const struct vt_state *vt, int row)
{
    return (vt->sb_head_ + row) % vt->sb_lines_;
}
static struct vt_cell *vt_cell_at__(struct vt_state *vt, int row, int col)
{
    if (!vt->cells_ || row < 0 || row >= vt->sb_lines_ || col < 0 || col >= vt->sb_cols_)
        return 0;
    int slot = vt_row_slot__(vt, row);
    return &vt->cells_[(usize)slot * (usize)vt->sb_cols_ + (usize)col];
}
static void vt_clear_slot__(struct vt_state *vt, int slot, u32 bg, bool is_def_bg)
{
    if (!vt->cells_ || slot < 0 || slot >= vt->sb_lines_)
        return;
    struct vt_cell *row = vt->cells_ + (usize)slot * (usize)vt->sb_cols_;
    for (int c = 0; c < vt->sb_cols_; c++)
    {
        row[c].cp_ = ' ';
        row[c].fg_ = pal_fg__;
        row[c].bg_ = bg;
        row[c].attr_ = 0;
        row[c].is_def_fg_ = 1;
        row[c].is_def_bg_ = is_def_bg ? 1 : 0;
        row[c].pad_ = 0;
    }
}
static void vt_reset_state__(struct vt_state *vt)
{
    vt->col_ = 0;
    vt->row_ = 0;
    vt->saved_col_ = 0;
    vt->saved_row_ = 0;
    vt->scroll_top_ = 0;
    vt->scroll_bot_ = term__rows() - 1;
    vt->cur_fg_ = pal_fg__;
    vt->cur_bg_ = pal_bg__;
    vt->is_def_fg_ = true;
    vt->is_def_bg_ = true;
    vt->is_rev_ = false;
    vt->is_bold_ = false;
    vt->is_dim_ = false;
    vt->is_underline_ = false;
    vt->is_cursor_hidden_ = false;
    vt->is_wrap_pend_ = false;
    vt->utf8_cp_ = 0;
    vt->utf8_rem_ = 0;
    vt->last_cp_ = ' ';
    vt->is_init_ = true;
}
static bool vt_ensure_buf__(struct vt_state *vt)
{
    if (!vt->is_init_)
        vt_reset_state__(vt);
    int need_cols = term__cols();
    int need_lines = vt_cfg_sb_lines__;
    if (vt->cells_ && vt->sb_cols_ >= need_cols && vt->sb_lines_ == need_lines)
        return true;
    if (!is_video_active())
        return false;
    usize sz = (usize)need_lines * (usize)need_cols * sizeof(struct vt_cell);
    struct vt_cell *nb = (struct vt_cell *)malloc_kern(sz);
    if (!nb)
        return vt->cells_ != 0;
    struct vt_cell *old = vt->cells_;
    int old_lines = vt->sb_lines_;
    int old_cols = vt->sb_cols_;
    int old_head = vt->sb_head_;
    int old_hist = vt->sb_hist_;
    vt->cells_ = nb;
    vt->sb_lines_ = need_lines;
    vt->sb_cols_ = need_cols;
    vt->sb_head_ = 0;
    vt->sb_hist_ = 0;
    vt->sb_view_ = 0;
    for (int i = 0; i < need_lines; i++)
        vt_clear_slot__(vt, i, pal_bg__, true);
    if (old && old_lines > 0 && old_cols > 0)
    {
        int copy_cols = (old_cols < need_cols) ? old_cols : need_cols;
        int vis = term__rows();
        int keep_hist = old_hist;
        int max_hist = need_lines - vis;
        if (keep_hist > max_hist)
            keep_hist = max_hist;
        if (keep_hist < 0)
            keep_hist = 0;
        int total = keep_hist + vis;
        if (total > old_lines)
            total = old_lines;
        if (total > need_lines)
            total = need_lines;
        int start_old = (old_head + old_lines - keep_hist) % old_lines;
        for (int r = 0; r < total; r++)
        {
            int os = (start_old + r) % old_lines;
            struct vt_cell *src = old + (usize)os * (usize)old_cols;
            struct vt_cell *dst = nb + (usize)r * (usize)need_cols;
            for (int c = 0; c < copy_cols; c++)
                dst[c] = src[c];
        }
        vt->sb_head_ = keep_hist % need_lines;
        vt->sb_hist_ = keep_hist;
        mfree_kern(old);
    }
    return true;
}
static bool is_vt_visible__(const struct vt_state *vt)
{
    return is_video_active() && !is_serial_console() && (vt == &vts__[active_vt__]);
}
static void vt_draw_cell_px__(int row, int col, const struct vt_cell *cell)
{
    int x = vt_org_x__() + col * term__cell_w();
    int y = vt_org_y__() + row * term__cell_h();
    font__draw_cell_cp(x, y, cell->cp_, vt_cell_fg__(cell), vt_cell_bg__(cell), cell->attr_);
}
static void vt_draw_cursor__(struct vt_state *vt, bool show)
{
    if (!is_vt_visible__(vt) || vt->sb_view_ > 0)
        return;
    int rows = term__rows();
    int cols = term__cols();
    int r = vt->row_;
    int c = vt->col_;
    if (r < 0)
        r = 0;
    if (r >= rows)
        r = rows - 1;
    if (c < 0)
        c = 0;
    if (c >= cols)
        c = cols - 1;
    int cw = term__cell_w();
    int ch = term__cell_h();
    int x = vt_org_x__() + c * cw;
    int y = vt_org_y__() + r * ch;
    struct vt_cell blank = {' ', pal_fg__, pal_bg__, 0, 1, 1, 0};
    struct vt_cell *cell = vt_cell_at__(vt, r, c);
    if (!cell)
        cell = &blank;
    if (!show || vt->is_cursor_hidden_)
    {
        font__draw_cell_cp(x, y, cell->cp_, vt_cell_fg__(cell), vt_cell_bg__(cell), cell->attr_);
        return;
    }
    int th = font__scale() * 2;
    if (th < 2)
        th = 2;
    if (cursor_style__ == VT_CUR_BLOCK)
    {
        font__draw_cell_cp(x, y, cell->cp_, pal_bg__, pal_cursor__, cell->attr_);
    }
    else if (cursor_style__ == VT_CUR_BAR)
    {
        font__draw_cell_cp(x, y, cell->cp_, vt_cell_fg__(cell), vt_cell_bg__(cell), cell->attr_);
        fill_rect(x, y, th, ch, pal_cursor__);
    }
    else
    {
        font__draw_cell_cp(x, y, cell->cp_, vt_cell_fg__(cell), vt_cell_bg__(cell), cell->attr_);
        fill_rect(x, y + ch - th, cw, th, pal_cursor__);
    }
}
static void vt_draw_badge__(const char *label, u32 fg, u32 bg)
{
    if (!is_video_active() || !label || !label[0])
        return;
    int len = (int)strlen(label);
    int cols = term__cols();
    if (len > cols)
        len = cols;
    int start_c = cols - len;
    int ox = vt_org_x__();
    int oy = vt_org_y__();
    int cw = term__cell_w();
    for (int i = 0; i < len; i++)
        font__draw_cell_cp(ox + (start_c + i) * cw, oy, (u32)(u8)label[i], fg, bg, FONT_ATTR_BOLD);
}
static void vt_redraw_active__(void)
{
    if (!is_video_active() || is_serial_console())
        return;
    struct vt_state *vt = &vts__[active_vt__];
    if (!vt_ensure_buf__(vt))
    {
        fill_rect(0, 0, SCREEN_W, SCREEN_H, pal_bg__);
        return;
    }
    int rows = term__rows();
    int cols = term__cols();
    fill_rect(0, 0, SCREEN_W, SCREEN_H, pal_bg__);
    int top_slot = (vt->sb_head_ + vt->sb_lines_ - vt->sb_view_) % vt->sb_lines_;
    for (int r = 0; r < rows; r++)
    {
        int slot = (top_slot + r) % vt->sb_lines_;
        struct vt_cell *line = vt->cells_ + (usize)slot * (usize)vt->sb_cols_;
        int draw_cols = (cols < vt->sb_cols_) ? cols : vt->sb_cols_;
        for (int c = 0; c < draw_cols; c++)
            vt_draw_cell_px__(r, c, &line[c]);
    }
    if (vt->sb_view_ > 0)
    {
        char badge[32];
        int p = 0;
        const char *pfx = " SCROLL -";
        while (*pfx)
            badge[p++] = *pfx++;
        char num[12];
        int nl = 0;
        int v = vt->sb_view_;
        do
        {
            num[nl++] = (char)('0' + (v % 10));
            v /= 10;
        } while (v > 0);
        while (nl > 0)
            badge[p++] = num[--nl];
        badge[p++] = ' ';
        badge[p] = '\0';
        vt_draw_badge__(badge, pal_bg__, pal_cursor__);
    }
    else
    {
        if (active_vt__ > 0)
        {
            char badge[12] = {' ', 'V', 'T', (char)('1' + active_vt__), ' ', '\0'};
            vt_draw_badge__(badge, pal_bg__, pal_ansi__[2]);
        }
        vt_draw_cursor__(vt, true);
    }
}
static void vt_snap_live__(struct vt_state *vt)
{
    if (vt->sb_view_ <= 0)
        return;
    vt->sb_view_ = 0;
    if (is_vt_visible__(vt))
        vt_redraw_active__();
}
static void vt_scroll_region_up__(struct vt_state *vt, int top, int bot, int n)
{
    int rows = term__rows();
    if (top < 0)
        top = 0;
    if (bot >= rows)
        bot = rows - 1;
    if (top > bot || n <= 0)
        return;
    if (n > (bot - top + 1))
        n = bot - top + 1;
    u32 eff_bg = vt_eff_bg__(vt);
    bool is_def_bg = (!vt->is_rev_ && vt->is_def_bg_);
    vt_ensure_buf__(vt);
    bool is_full = (top == 0 && bot == rows - 1);
    if (is_full && !vt->is_alt_ && vt->cells_)
    {
        int max_hist = vt->sb_lines_ - rows;
        for (int k = 0; k < n; k++)
        {
            vt->sb_head_ = (vt->sb_head_ + 1) % vt->sb_lines_;
            vt_clear_slot__(vt, vt_row_slot__(vt, rows - 1), eff_bg, is_def_bg);
            if (vt->sb_hist_ < max_hist)
                vt->sb_hist_++;
        }
        if (is_vt_visible__(vt) && vt->sb_view_ == 0)
        {
            int oy = vt_org_y__();
            int ch = term__cell_h();
            if (oy == 0 && rows * ch == SCREEN_H)
                video__scroll_up(n * ch, eff_bg);
            else
                video__scroll_region(oy, rows * ch, n * ch, eff_bg);
        }
        return;
    }
    if (vt->cells_)
    {
        for (int r = top; r <= bot - n; r++)
        {
            struct vt_cell *dst = vt_cell_at__(vt, r, 0);
            struct vt_cell *src = vt_cell_at__(vt, r + n, 0);
            if (dst && src)
                memcpy(dst, src, (usize)vt->sb_cols_ * sizeof(struct vt_cell));
        }
        for (int r = bot - n + 1; r <= bot; r++)
            vt_clear_slot__(vt, vt_row_slot__(vt, r), eff_bg, is_def_bg);
    }
    if (is_vt_visible__(vt) && vt->sb_view_ == 0)
    {
        int oy = vt_org_y__();
        int ch = term__cell_h();
        video__scroll_region(oy + top * ch, (bot - top + 1) * ch, n * ch, eff_bg);
    }
}
static void vt_scroll_region_down__(struct vt_state *vt, int top, int bot, int n)
{
    int rows = term__rows();
    if (top < 0)
        top = 0;
    if (bot >= rows)
        bot = rows - 1;
    if (top > bot || n <= 0)
        return;
    if (n > (bot - top + 1))
        n = bot - top + 1;
    u32 eff_bg = vt_eff_bg__(vt);
    bool is_def_bg = (!vt->is_rev_ && vt->is_def_bg_);
    vt_ensure_buf__(vt);
    if (vt->cells_)
    {
        for (int r = bot; r >= top + n; r--)
        {
            struct vt_cell *dst = vt_cell_at__(vt, r, 0);
            struct vt_cell *src = vt_cell_at__(vt, r - n, 0);
            if (dst && src)
                memcpy(dst, src, (usize)vt->sb_cols_ * sizeof(struct vt_cell));
        }
        for (int r = top; r < top + n; r++)
            vt_clear_slot__(vt, vt_row_slot__(vt, r), eff_bg, is_def_bg);
    }
    if (is_vt_visible__(vt) && vt->sb_view_ == 0)
    {
        int oy = vt_org_y__();
        int ch = term__cell_h();
        video__scroll_region(oy + top * ch, (bot - top + 1) * ch, -(n * ch), eff_bg);
    }
}
static void vt_erase_span__(struct vt_state *vt, int row, int c_start, int c_end)
{
    int rows = term__rows();
    int cols = term__cols();
    if (row < 0 || row >= rows)
        return;
    if (c_start < 0)
        c_start = 0;
    if (c_end > cols)
        c_end = cols;
    if (c_start >= c_end)
        return;
    u32 eff_bg = vt_eff_bg__(vt);
    bool is_def_bg = (!vt->is_rev_ && vt->is_def_bg_);
    if (vt->cells_)
    {
        for (int c = c_start; c < c_end; c++)
        {
            struct vt_cell *cell = vt_cell_at__(vt, row, c);
            if (cell)
            {
                cell->cp_ = ' ';
                cell->fg_ = pal_fg__;
                cell->bg_ = eff_bg;
                cell->attr_ = 0;
                cell->is_def_fg_ = 1;
                cell->is_def_bg_ = is_def_bg ? 1 : 0;
            }
        }
    }
    if (is_vt_visible__(vt) && vt->sb_view_ == 0)
    {
        int cw = term__cell_w();
        int ch = term__cell_h();
        fill_rect(vt_org_x__() + c_start * cw, vt_org_y__() + row * ch, (c_end - c_start) * cw, ch, eff_bg);
    }
}
static void vt_clear__(struct vt_state *vt)
{
    u32 eff_bg = vt_eff_bg__(vt);
    bool is_def_bg = (!vt->is_rev_ && vt->is_def_bg_);
    int rows = term__rows();
    if (vt->cells_)
    {
        for (int r = 0; r < rows; r++)
            vt_clear_slot__(vt, vt_row_slot__(vt, r), eff_bg, is_def_bg);
        vt->sb_view_ = 0;
    }
    if (is_vt_visible__(vt))
        fill_rect(0, 0, SCREEN_W, SCREEN_H, eff_bg);
    vt->col_ = 0;
    vt->row_ = 0;
    vt->is_wrap_pend_ = false;
}
static void vt_enter_alt__(struct vt_state *vt)
{
    if (vt->is_alt_)
        return;
    vt_ensure_buf__(vt);
    int rows = term__rows();
    int cols = term__cols();
    if (vt->alt_save_)
    {
        mfree_kern(vt->alt_save_);
        vt->alt_save_ = 0;
    }
    if (vt->cells_)
    {
        usize sz = (usize)rows * (usize)cols * sizeof(struct vt_cell);
        vt->alt_save_ = (struct vt_cell *)malloc_kern(sz);
        if (vt->alt_save_)
        {
            vt->alt_rows_ = rows;
            vt->alt_cols_ = cols;
            int copy_c = (cols < vt->sb_cols_) ? cols : vt->sb_cols_;
            for (int r = 0; r < rows; r++)
            {
                struct vt_cell *src = vt_cell_at__(vt, r, 0);
                if (src)
                    memcpy(vt->alt_save_ + (usize)r * (usize)cols, src, (usize)copy_c * sizeof(struct vt_cell));
            }
        }
    }
    vt->alt_col_ = vt->col_;
    vt->alt_row_ = vt->row_;
    vt->alt_saved_col_ = vt->saved_col_;
    vt->alt_saved_row_ = vt->saved_row_;
    vt->alt_fg_ = vt->cur_fg_;
    vt->alt_bg_ = vt->cur_bg_;
    vt->alt_def_fg_ = vt->is_def_fg_;
    vt->alt_def_bg_ = vt->is_def_bg_;
    vt->alt_rev_ = vt->is_rev_;
    vt->alt_bold_ = vt->is_bold_;
    vt->alt_dim_ = vt->is_dim_;
    vt->alt_ul_ = vt->is_underline_;
    vt->alt_hidden_ = vt->is_cursor_hidden_;
    vt->alt_wrap_ = vt->is_wrap_pend_;
    vt->is_alt_ = true;
    vt->scroll_top_ = 0;
    vt->scroll_bot_ = rows - 1;
    vt_clear__(vt);
}
static void vt_leave_alt__(struct vt_state *vt)
{
    if (!vt->is_alt_)
        return;
    vt->is_alt_ = false;
    int rows = term__rows();
    int cols = term__cols();
    if (vt->cells_ && vt->alt_save_)
    {
        int copy_r = (vt->alt_rows_ < rows) ? vt->alt_rows_ : rows;
        int copy_c = (vt->alt_cols_ < cols) ? vt->alt_cols_ : cols;
        if (copy_c > vt->sb_cols_)
            copy_c = vt->sb_cols_;
        for (int r = 0; r < rows; r++)
            vt_clear_slot__(vt, vt_row_slot__(vt, r), pal_bg__, true);
        for (int r = 0; r < copy_r; r++)
        {
            struct vt_cell *dst = vt_cell_at__(vt, r, 0);
            if (dst)
                memcpy(dst, vt->alt_save_ + (usize)r * (usize)vt->alt_cols_, (usize)copy_c * sizeof(struct vt_cell));
        }
        mfree_kern(vt->alt_save_);
        vt->alt_save_ = 0;
    }
    vt->col_ = vt->alt_col_;
    vt->row_ = vt->alt_row_;
    vt->saved_col_ = vt->alt_saved_col_;
    vt->saved_row_ = vt->alt_saved_row_;
    vt->cur_fg_ = vt->alt_fg_;
    vt->cur_bg_ = vt->alt_bg_;
    vt->is_def_fg_ = vt->alt_def_fg_;
    vt->is_def_bg_ = vt->alt_def_bg_;
    vt->is_rev_ = vt->alt_rev_;
    vt->is_bold_ = vt->alt_bold_;
    vt->is_dim_ = vt->alt_dim_;
    vt->is_underline_ = vt->alt_ul_;
    vt->is_cursor_hidden_ = vt->alt_hidden_;
    vt->is_wrap_pend_ = vt->alt_wrap_;
    vt->scroll_top_ = 0;
    vt->scroll_bot_ = rows - 1;
    if (is_vt_visible__(vt))
    {
        vt_redraw_active__();
        video__flush();
    }
}
static void vt_fmt_cpr__(const struct vt_state *vt, char out_cpr[32])
{
    int row = vt->row_ + 1;
    int col = vt->col_ + 1;
    int cols = term__cols();
    if (row < 1)
        row = 1;
    if (col < 1)
        col = 1;
    if (col > cols)
        col = cols;
    int pos = 0;
    out_cpr[pos++] = '\033';
    out_cpr[pos++] = '[';
    char tmp[16];
    int n = 0;
    int tr = row;
    do
    {
        tmp[n++] = (char)('0' + (tr % 10));
        tr /= 10;
    } while (tr > 0);
    while (n > 0)
        out_cpr[pos++] = tmp[--n];
    out_cpr[pos++] = ';';
    int tc = col;
    do
    {
        tmp[n++] = (char)('0' + (tc % 10));
        tc /= 10;
    } while (tc > 0);
    while (n > 0)
        out_cpr[pos++] = tmp[--n];
    out_cpr[pos++] = 'R';
    out_cpr[pos] = '\0';
}
static u32 vt_ansi_256__(int idx)
{
    if (idx < 0 || idx > 255)
        return pal_fg__;
    if (idx < 16)
        return pal_ansi__[idx];
    if (idx < 232)
    {
        int v = idx - 16;
        int r = v / 36;
        int g = (v / 6) % 6;
        int b = v % 6;
        u32 rc = r ? (u32)(r * 40 + 55) : 0;
        u32 gc = g ? (u32)(g * 40 + 55) : 0;
        u32 bc = b ? (u32)(b * 40 + 55) : 0;
        return (rc << 16) | (gc << 8) | bc;
    }
    u32 gray = (u32)((idx - 232) * 10 + 8);
    return (gray << 16) | (gray << 8) | gray;
}
static void vt_apply_sgr__(struct vt_state *vt, const int *params, int param_cnt)
{
    for (int i = 0; i < param_cnt; i++)
    {
        int code = params[i];
        if (code == 0)
        {
            vt->cur_fg_ = pal_fg__;
            vt->cur_bg_ = pal_bg__;
            vt->is_def_fg_ = true;
            vt->is_def_bg_ = true;
            vt->is_rev_ = false;
            vt->is_bold_ = false;
            vt->is_dim_ = false;
            vt->is_underline_ = false;
        }
        else if (code == 1)
        {
            vt->is_bold_ = true;
            vt->is_dim_ = false;
        }
        else if (code == 2)
        {
            vt->is_dim_ = true;
            vt->is_bold_ = false;
        }
        else if (code == 4)
            vt->is_underline_ = true;
        else if (code == 7)
            vt->is_rev_ = true;
        else if (code == 22)
        {
            vt->is_bold_ = false;
            vt->is_dim_ = false;
        }
        else if (code == 24)
            vt->is_underline_ = false;
        else if (code == 27)
            vt->is_rev_ = false;
        else if (code == 38 || code == 48)
        {
            bool is_bg = (code == 48);
            if (i + 2 < param_cnt && params[i + 1] == 5)
            {
                u32 rgb = vt_ansi_256__(params[i + 2]);
                if (is_bg)
                {
                    vt->cur_bg_ = rgb;
                    vt->is_def_bg_ = false;
                }
                else
                {
                    vt->cur_fg_ = rgb;
                    vt->is_def_fg_ = false;
                }
                i += 2;
            }
            else if (i + 4 < param_cnt && params[i + 1] == 2)
            {
                u32 r = (u32)(params[i + 2] & 0xFF);
                u32 g = (u32)(params[i + 3] & 0xFF);
                u32 b = (u32)(params[i + 4] & 0xFF);
                u32 rgb = (r << 16) | (g << 8) | b;
                if (is_bg)
                {
                    vt->cur_bg_ = rgb;
                    vt->is_def_bg_ = false;
                }
                else
                {
                    vt->cur_fg_ = rgb;
                    vt->is_def_fg_ = false;
                }
                i += 4;
            }
        }
        else if (code >= 30 && code <= 37)
        {
            vt->cur_fg_ = pal_ansi__[code - 30];
            vt->is_def_fg_ = false;
        }
        else if (code == 39)
        {
            vt->cur_fg_ = pal_fg__;
            vt->is_def_fg_ = true;
        }
        else if (code >= 40 && code <= 47)
        {
            vt->cur_bg_ = pal_ansi__[code - 40];
            vt->is_def_bg_ = false;
        }
        else if (code == 49)
        {
            vt->cur_bg_ = pal_bg__;
            vt->is_def_bg_ = true;
        }
        else if (code >= 90 && code <= 97)
        {
            vt->cur_fg_ = pal_ansi__[8 + (code - 90)];
            vt->is_def_fg_ = false;
        }
        else if (code >= 100 && code <= 107)
        {
            vt->cur_bg_ = pal_ansi__[8 + (code - 100)];
            vt->is_def_bg_ = false;
        }
    }
}
static void vt_newline__(struct vt_state *vt, bool do_cr)
{
    int rows = term__rows();
    int top = vt->scroll_top_;
    int bot = vt->scroll_bot_;
    if (bot < top || bot >= rows)
    {
        top = 0;
        bot = rows - 1;
    }
    vt->is_wrap_pend_ = false;
    if (do_cr)
        vt->col_ = 0;
    if (vt->row_ == bot)
        vt_scroll_region_up__(vt, top, bot, 1);
    else if (vt->row_ + 1 < rows)
        vt->row_++;
}
static void vt_emit_cp__(struct vt_state *vt, u32 cp, bool do_onlcr)
{
    int rows = term__rows();
    int cols = term__cols();
    if (cp == '\n')
    {
        vt_newline__(vt, do_onlcr);
        return;
    }
    if (cp == '\r')
    {
        vt->is_wrap_pend_ = false;
        vt->col_ = 0;
        return;
    }
    if (cp == '\t')
    {
        int next_col = ((vt->col_ / 8) + 1) * 8;
        if (next_col >= cols)
            next_col = cols - 1;
        vt->col_ = next_col;
        vt->is_wrap_pend_ = false;
        return;
    }
    if (cp == '\b')
    {
        if (vt->is_wrap_pend_)
            vt->is_wrap_pend_ = false;
        else if (vt->col_ > 0)
            vt->col_--;
        return;
    }
    if (cp < 32U)
        return;
    if (vt->is_wrap_pend_)
    {
        vt->is_wrap_pend_ = false;
        vt->col_ = 0;
        vt_newline__(vt, false);
    }
    if (!vt->is_alt_)
    {
        vt_snap_live__(vt);
        vt_ensure_buf__(vt);
    }
    u32 eff_fg = vt_eff_fg__(vt);
    u32 eff_bg = vt_eff_bg__(vt);
    u8 attr = vt_cur_attr__(vt);
    bool def_fg = (!vt->is_rev_ && vt->is_def_fg_);
    bool def_bg = (!vt->is_rev_ && vt->is_def_bg_);
    if (vt->row_ >= rows)
        vt->row_ = rows - 1;
    if (vt->col_ >= cols)
        vt->col_ = cols - 1;
    struct vt_cell cell;
    cell.cp_ = cp;
    cell.fg_ = eff_fg;
    cell.bg_ = eff_bg;
    cell.attr_ = attr;
    cell.is_def_fg_ = def_fg ? 1 : 0;
    cell.is_def_bg_ = def_bg ? 1 : 0;
    cell.pad_ = 0;
    struct vt_cell *slot = vt_cell_at__(vt, vt->row_, vt->col_);
    if (slot)
        *slot = cell;
    if (is_vt_visible__(vt) && vt->sb_view_ == 0)
        vt_draw_cell_px__(vt->row_, vt->col_, &cell);
    if (vt->col_ >= cols - 1)
    {
        vt->col_ = cols - 1;
        vt->is_wrap_pend_ = true;
    }
    else
    {
        vt->col_++;
    }
    vt->last_cp_ = cp;
}
static void vt_emit_byte__(struct vt_state *vt, u8 b, bool do_onlcr)
{
    if (vt->utf8_rem_ > 0)
    {
        if ((b & 0xC0U) == 0x80U)
        {
            vt->utf8_cp_ = (vt->utf8_cp_ << 6) | (u32)(b & 0x3FU);
            vt->utf8_rem_--;
            if (vt->utf8_rem_ == 0)
                vt_emit_cp__(vt, vt->utf8_cp_, do_onlcr);
            return;
        }
        vt->utf8_rem_ = 0;
        vt_emit_cp__(vt, 0xFFFDU, do_onlcr);
    }
    if (b < 0x80U)
    {
        vt_emit_cp__(vt, (u32)b, do_onlcr);
        return;
    }
    if ((b & 0xE0U) == 0xC0U)
    {
        vt->utf8_cp_ = (u32)(b & 0x1FU);
        vt->utf8_rem_ = 1;
    }
    else if ((b & 0xF0U) == 0xE0U)
    {
        vt->utf8_cp_ = (u32)(b & 0x0FU);
        vt->utf8_rem_ = 2;
    }
    else if ((b & 0xF8U) == 0xF0U)
    {
        vt->utf8_cp_ = (u32)(b & 0x07U);
        vt->utf8_rem_ = 3;
    }
    else
    {
        vt_emit_cp__(vt, 0xFFFDU, do_onlcr);
    }
}
static void vt_handle_csi__(struct vt_state *vt, char priv, char cmd, const int *params, int param_cnt, bool do_onlcr, char out_cpr[32], bool *out_send_cpr)
{
    int rows = term__rows();
    int cols = term__cols();
    if (cmd == 'm' && priv == 0)
    {
        vt_apply_sgr__(vt, params, param_cnt);
    }
    else if (cmd == 'J')
    {
        if (params[0] == 2 || params[0] == 3)
        {
            vt_clear__(vt);
        }
        else if (params[0] == 1)
        {
            for (int r = 0; r < vt->row_; r++)
                vt_erase_span__(vt, r, 0, cols);
            vt_erase_span__(vt, vt->row_, 0, vt->col_ + 1);
        }
        else
        {
            vt_erase_span__(vt, vt->row_, vt->col_, cols);
            for (int r = vt->row_ + 1; r < rows; r++)
                vt_erase_span__(vt, r, 0, cols);
        }
    }
    else if (cmd == 'K')
    {
        if (params[0] == 0)
            vt_erase_span__(vt, vt->row_, vt->col_, cols);
        else if (params[0] == 1)
            vt_erase_span__(vt, vt->row_, 0, vt->col_ + 1);
        else if (params[0] == 2)
            vt_erase_span__(vt, vt->row_, 0, cols);
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'H' || cmd == 'f')
    {
        int y = params[0] ? (params[0] - 1) : 0;
        int x = params[1] ? (params[1] - 1) : 0;
        if (y < 0)
            y = 0;
        if (y >= rows)
            y = rows - 1;
        if (x < 0)
            x = 0;
        if (x >= cols)
            x = cols - 1;
        vt->row_ = y;
        vt->col_ = x;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'G' || cmd == '`')
    {
        int x = params[0] ? (params[0] - 1) : 0;
        if (x < 0)
            x = 0;
        if (x >= cols)
            x = cols - 1;
        vt->col_ = x;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'd')
    {
        int y = params[0] ? (params[0] - 1) : 0;
        if (y < 0)
            y = 0;
        if (y >= rows)
            y = rows - 1;
        vt->row_ = y;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'A')
    {
        int n = params[0] ? params[0] : 1;
        vt->row_ -= n;
        if (vt->row_ < 0)
            vt->row_ = 0;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'B')
    {
        int n = params[0] ? params[0] : 1;
        vt->row_ += n;
        if (vt->row_ >= rows)
            vt->row_ = rows - 1;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'E')
    {
        int n = params[0] ? params[0] : 1;
        vt->col_ = 0;
        vt->row_ += n;
        if (vt->row_ >= rows)
            vt->row_ = rows - 1;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'F')
    {
        int n = params[0] ? params[0] : 1;
        vt->col_ = 0;
        vt->row_ -= n;
        if (vt->row_ < 0)
            vt->row_ = 0;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'C')
    {
        int n = params[0] ? params[0] : 1;
        vt->col_ += n;
        if (vt->col_ >= cols)
            vt->col_ = cols - 1;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'D')
    {
        int n = params[0] ? params[0] : 1;
        vt->col_ -= n;
        if (vt->col_ < 0)
            vt->col_ = 0;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'X')
    {
        int n = params[0] ? params[0] : 1;
        vt_erase_span__(vt, vt->row_, vt->col_, vt->col_ + n);
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'S')
    {
        int n = params[0] ? params[0] : 1;
        vt_scroll_region_up__(vt, vt->scroll_top_, vt->scroll_bot_, n);
    }
    else if (cmd == 'T')
    {
        int n = params[0] ? params[0] : 1;
        vt_scroll_region_down__(vt, vt->scroll_top_, vt->scroll_bot_, n);
    }
    else if (cmd == 'L')
    {
        int n = params[0] ? params[0] : 1;
        if (vt->row_ >= vt->scroll_top_ && vt->row_ <= vt->scroll_bot_)
            vt_scroll_region_down__(vt, vt->row_, vt->scroll_bot_, n);
    }
    else if (cmd == 'M')
    {
        int n = params[0] ? params[0] : 1;
        if (vt->row_ >= vt->scroll_top_ && vt->row_ <= vt->scroll_bot_)
            vt_scroll_region_up__(vt, vt->row_, vt->scroll_bot_, n);
    }
    else if (cmd == 'P' && vt->cells_)
    {
        int n = params[0] ? params[0] : 1;
        if (n > cols - vt->col_)
            n = cols - vt->col_;
        for (int c = vt->col_; c < cols - n; c++)
        {
            struct vt_cell *dst = vt_cell_at__(vt, vt->row_, c);
            struct vt_cell *src = vt_cell_at__(vt, vt->row_, c + n);
            if (dst && src)
            {
                *dst = *src;
                if (is_vt_visible__(vt) && vt->sb_view_ == 0)
                    vt_draw_cell_px__(vt->row_, c, dst);
            }
        }
        vt_erase_span__(vt, vt->row_, cols - n, cols);
    }
    else if (cmd == '@' && vt->cells_)
    {
        int n = params[0] ? params[0] : 1;
        if (n > cols - vt->col_)
            n = cols - vt->col_;
        for (int c = cols - 1; c >= vt->col_ + n; c--)
        {
            struct vt_cell *dst = vt_cell_at__(vt, vt->row_, c);
            struct vt_cell *src = vt_cell_at__(vt, vt->row_, c - n);
            if (dst && src)
            {
                *dst = *src;
                if (is_vt_visible__(vt) && vt->sb_view_ == 0)
                    vt_draw_cell_px__(vt->row_, c, dst);
            }
        }
        vt_erase_span__(vt, vt->row_, vt->col_, vt->col_ + n);
    }
    else if (cmd == 'r' && priv == 0)
    {
        int top = params[0] ? (params[0] - 1) : 0;
        int bot = (param_cnt >= 2 && params[1]) ? (params[1] - 1) : (rows - 1);
        if (top < 0)
            top = 0;
        if (bot >= rows)
            bot = rows - 1;
        if (top < bot)
        {
            vt->scroll_top_ = top;
            vt->scroll_bot_ = bot;
        }
        else
        {
            vt->scroll_top_ = 0;
            vt->scroll_bot_ = rows - 1;
        }
        vt->row_ = 0;
        vt->col_ = 0;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'b')
    {
        int n = params[0] ? params[0] : 1;
        if (n > cols)
            n = cols;
        while (n-- > 0)
            vt_emit_cp__(vt, vt->last_cp_, do_onlcr);
    }
    else if (cmd == 's')
    {
        vt->saved_col_ = vt->col_;
        vt->saved_row_ = vt->row_;
    }
    else if (cmd == 'u')
    {
        vt->col_ = vt->saved_col_;
        vt->row_ = vt->saved_row_;
        if (vt->col_ >= cols)
            vt->col_ = cols - 1;
        if (vt->row_ >= rows)
            vt->row_ = rows - 1;
        vt->is_wrap_pend_ = false;
    }
    else if (cmd == 'h' && priv == '?')
    {
        if (params[0] == 25)
            vt->is_cursor_hidden_ = false;
        else if (params[0] == 1049 || params[0] == 47 || params[0] == 1047)
            vt_enter_alt__(vt);
    }
    else if (cmd == 'l' && priv == '?')
    {
        if (params[0] == 25)
            vt->is_cursor_hidden_ = true;
        else if (params[0] == 1049 || params[0] == 47 || params[0] == 1047)
            vt_leave_alt__(vt);
    }
    else if (cmd == 'n' && params[0] == 6 && priv == 0)
    {
        if (!is_serial_console())
        {
            vt_fmt_cpr__(vt, out_cpr);
            *out_send_cpr = true;
        }
    }
}
void term__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    active_vt__ = 0;
    for (int i = 0; i < VT_COUNT; i++)
        vt_reset_state__(&vts__[i]);
    vt_ensure_buf__(&vts__[0]);
    fill_rect(0, 0, SCREEN_W, SCREEN_H, pal_bg__);
    input_pos__ = 0;
    input_buf__[0] = '\0';
    prompt_end_col__ = 0;
    spin_unlock_irqrestore(&term_lock__, flags);
}
void term__set_title(const char *title)
{
    (void)title;
}
void term__clear(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    vt_clear__(&vts__[active_vt__]);
    vt_draw_cursor__(&vts__[active_vt__], true);
    spin_unlock_irqrestore(&term_lock__, flags);
}
void term__print_char_vt(int vt_idx, char c)
{
    if (vt_idx < 0 || vt_idx >= VT_COUNT)
        vt_idx = 0;
    bool has_vid = is_video_active();
    if (vt_idx == 0 && (!has_vid || !is_kbd_console()))
    {
        char buf[2] = {c, '\0'};
        term__serial_puts(buf);
    }
    if (!has_vid || is_serial_console())
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    struct vt_state *vt = &vts__[vt_idx];
    if (!vt->is_init_)
        vt_reset_state__(vt);
    vt_draw_cursor__(vt, false);
    vt_emit_byte__(vt, (u8)c, is_console_onlcr());
    vt_draw_cursor__(vt, true);
    spin_unlock_irqrestore(&term_lock__, flags);
}
void term__print_char(char c)
{
    term__print_char_vt(active_vt__, c);
}
void term__print_vt(int vt_idx, const char *str)
{
    if (!str)
        return;
    if (vt_idx < 0 || vt_idx >= VT_COUNT)
        vt_idx = 0;
    bool has_vid = is_video_active();
    if (vt_idx == 0 && (!has_vid || !is_kbd_console()))
        term__serial_puts(str);
    if (!has_vid || is_serial_console())
        return;
    char cpr_reply[32];
    bool send_cpr = false;
    irq_flags_t tflags;
    spin_lock_irqsave(&term_lock__, &tflags);
    struct vt_state *vt = &vts__[vt_idx];
    if (!vt->is_init_)
        vt_reset_state__(vt);
    vt_ensure_buf__(vt);
    vt_draw_cursor__(vt, false);
    bool do_onlcr = is_console_onlcr();
    while (*str)
    {
        u8 ch = (u8)*str++;
        if (ch == '\033')
        {
            vt->utf8_rem_ = 0;
            if (*str == '[')
            {
                str++;
                char priv = 0;
                if (*str == '?' || *str == '>' || *str == '=')
                    priv = *str++;
                int params[16] = {0};
                int p_idx = 0;
                bool has_any = false;
                while ((*str >= '0' && *str <= '9') || *str == ';')
                {
                    if (*str == ';')
                    {
                        has_any = true;
                        if (p_idx < 15)
                            p_idx++;
                        str++;
                    }
                    else
                    {
                        has_any = true;
                        if (params[p_idx] < 4096)
                        {
                            params[p_idx] = params[p_idx] * 10 + (*str - '0');
                            if (params[p_idx] > 4096)
                                params[p_idx] = 4096;
                        }
                        str++;
                    }
                }
                int param_cnt = has_any ? (p_idx + 1) : 1;
                while ((u8)*str >= 0x20U && (u8)*str <= 0x2FU)
                    str++;
                char cmd = *str ? *str++ : '\0';
                vt_handle_csi__(vt, priv, cmd, params, param_cnt, do_onlcr, cpr_reply, &send_cpr);
            }
            else if (*str == ']')
            {
                str++;
                while (*str)
                {
                    if (*str == '\007')
                    {
                        str++;
                        break;
                    }
                    if (*str == '\033' && str[1] == '\\')
                    {
                        str += 2;
                        break;
                    }
                    str++;
                }
            }
            else if (*str == 'P' || *str == '^' || *str == '_')
            {
                str++;
                while (*str)
                {
                    if (*str == '\033' && str[1] == '\\')
                    {
                        str += 2;
                        break;
                    }
                    str++;
                }
            }
            else if (*str == '(' || *str == ')' || *str == '*' || *str == '+')
            {
                str++;
                if (*str)
                    str++;
            }
            else if (*str == '7')
            {
                str++;
                vt->saved_col_ = vt->col_;
                vt->saved_row_ = vt->row_;
            }
            else if (*str == '8')
            {
                str++;
                vt->col_ = vt->saved_col_;
                vt->row_ = vt->saved_row_;
                vt->is_wrap_pend_ = false;
            }
            else if (*str == 'M')
            {
                str++;
                if (vt->row_ == vt->scroll_top_)
                    vt_scroll_region_down__(vt, vt->scroll_top_, vt->scroll_bot_, 1);
                else if (vt->row_ > 0)
                    vt->row_--;
                vt->is_wrap_pend_ = false;
            }
            else if (*str == 'c')
            {
                str++;
                vt_reset_state__(vt);
                vt_clear__(vt);
            }
            else if (*str)
            {
                str++;
            }
            continue;
        }
        vt_emit_byte__(vt, ch, do_onlcr);
    }
    vt_draw_cursor__(vt, true);
    spin_unlock_irqrestore(&term_lock__, tflags);
    if (send_cpr)
        kbd__inject(cpr_reply);
}
void term__print(const char *str)
{
    term__print_vt(active_vt__, str);
}
void term__scroll_view(int delta_lines)
{
    if (!is_video_active() || is_serial_console() || delta_lines == 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    struct vt_state *vt = &vts__[active_vt__];
    if (vt->is_alt_ || !vt->cells_ || vt->sb_hist_ <= 0)
    {
        spin_unlock_irqrestore(&term_lock__, flags);
        return;
    }
    int next_view = vt->sb_view_ + delta_lines;
    if (next_view < 0)
        next_view = 0;
    if (next_view > vt->sb_hist_)
        next_view = vt->sb_hist_;
    if (next_view != vt->sb_view_)
    {
        vt->sb_view_ = next_view;
        vt_redraw_active__();
        video__flush();
    }
    spin_unlock_irqrestore(&term_lock__, flags);
}
void term__scroll_jump(bool is_top)
{
    if (!is_video_active() || is_serial_console())
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    struct vt_state *vt = &vts__[active_vt__];
    if (vt->is_alt_ || !vt->cells_)
    {
        spin_unlock_irqrestore(&term_lock__, flags);
        return;
    }
    int target = is_top ? vt->sb_hist_ : 0;
    if (target != vt->sb_view_)
    {
        vt->sb_view_ = target;
        vt_redraw_active__();
        video__flush();
    }
    spin_unlock_irqrestore(&term_lock__, flags);
}
void term__switch_vt(int vt_idx)
{
    if (vt_idx < 0 || vt_idx >= VT_COUNT)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    if (vt_idx == active_vt__)
    {
        spin_unlock_irqrestore(&term_lock__, flags);
        return;
    }
    active_vt__ = vt_idx;
    if (!vts__[active_vt__].is_init_)
        vt_reset_state__(&vts__[active_vt__]);
    if (is_video_active() && !is_serial_console())
    {
        vt_redraw_active__();
        video__flush();
    }
    spin_unlock_irqrestore(&term_lock__, flags);
}
int term__active_vt(void)
{
    return active_vt__;
}
static bool parse_hex_rgb(const char *s, u32 *out_rgb)
{
    if (!s || !out_rgb)
        return false;
    if (s[0] == '#')
        s++;
    else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    u32 val = 0;
    int digits = 0;
    while (*s)
    {
        char c = *s++;
        u32 d = 0;
        if (c >= '0' && c <= '9')
            d = (u32)(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = (u32)(10 + c - 'a');
        else if (c >= 'A' && c <= 'F')
            d = (u32)(10 + c - 'A');
        else
            return false;
        val = (val << 4) | d;
        digits++;
        if (digits > 6)
            return false;
    }
    if (digits != 6)
        return false;
    *out_rgb = val;
    return true;
}
static bool apply_theme_locked__(const char *name)
{
    if (!name || !name[0])
        return false;
    const char *lookup = ini__case_eq(name, "dark") ? "default" : name;
    for (usize i = 0; i < sizeof(vt_themes__) / sizeof(vt_themes__[0]); i++)
    {
        if (ini__case_eq(lookup, vt_themes__[i].name_))
        {
            strncpy(theme_name__, vt_themes__[i].name_, sizeof(theme_name__) - 1);
            theme_name__[sizeof(theme_name__) - 1] = '\0';
            pal_fg__ = vt_themes__[i].fg_;
            pal_bg__ = vt_themes__[i].bg_;
            pal_cursor__ = vt_themes__[i].cursor_;
            for (int c = 0; c < 16; c++)
                pal_ansi__[c] = vt_themes__[i].ansi_[c];
            return true;
        }
    }
    return false;
}
static void apply_resize_locked__(void)
{
    int rows = term__rows();
    int cols = term__cols();
    for (int i = 0; i < VT_COUNT; i++)
    {
        if (!vts__[i].is_init_)
            continue;
        vts__[i].scroll_top_ = 0;
        vts__[i].scroll_bot_ = rows - 1;
        if (vts__[i].row_ >= rows)
            vts__[i].row_ = rows - 1;
        if (vts__[i].col_ >= cols)
            vts__[i].col_ = cols - 1;
        if (vts__[i].cells_)
            vt_ensure_buf__(&vts__[i]);
    }
}
int term__apply_setting(const char *key, const char *val)
{
    if (!key || !val)
        return -1;
    if (ini__case_eq(key, "reload"))
    {
        term__load_config(val[0] ? val : "/System/Configuration/console.ini");
        return 0;
    }
    if (ini__case_eq(key, "font"))
    {
        if (!font__load_file(val))
            return -1;
        irq_flags_t flags;
        spin_lock_irqsave(&term_lock__, &flags);
        apply_resize_locked__();
        vt_redraw_active__();
        video__flush();
        spin_unlock_irqrestore(&term_lock__, flags);
        console__notify_resize();
        return 0;
    }
    bool is_geom = false;
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    int rc = 0;
    if (ini__case_eq(key, "scale"))
    {
        i32 sc = 0;
        if (ini__case_eq(val, "auto"))
            sc = 0;
        else if (!ini__parse_i32_range(val, 1, 3, &sc))
            rc = -1;
        if (rc == 0)
        {
            font__set_scale((int)sc);
            is_geom = true;
        }
    }
    else if (ini__case_eq(key, "pad_x"))
    {
        i32 px = -1;
        if (ini__case_eq(val, "auto"))
        {
            font__set_pad_x(-1);
            is_geom = true;
        }
        else if (!ini__parse_i32_range(val, 0, 2, &px))
        {
            rc = -1;
        }
        else
        {
            font__set_pad_x((int)px);
            is_geom = true;
        }
    }
    else if (ini__case_eq(key, "padding"))
    {
        i32 pd = 4;
        if (!ini__parse_i32_range(val, 0, 32, &pd))
            rc = -1;
        else
        {
            vt_pad_px__ = (int)pd;
            is_geom = true;
        }
    }
    else if (ini__case_eq(key, "scrollback"))
    {
        i32 sb = VT_DEFAULT_SB_LINES;
        if (!ini__parse_i32_range(val, VT_MIN_SB_LINES, VT_MAX_SB_LINES, &sb))
            rc = -1;
        else
        {
            vt_cfg_sb_lines__ = (int)sb;
            is_geom = true;
        }
    }
    else if (ini__case_eq(key, "theme"))
    {
        if (!apply_theme_locked__(val))
            rc = -1;
    }
    else if (ini__case_eq(key, "cursor"))
    {
        if (ini__case_eq(val, "underline"))
            cursor_style__ = VT_CUR_UNDERLINE;
        else if (ini__case_eq(val, "block"))
            cursor_style__ = VT_CUR_BLOCK;
        else if (ini__case_eq(val, "bar"))
            cursor_style__ = VT_CUR_BAR;
        else
            rc = -1;
    }
    else if (ini__case_eq(key, "fg"))
    {
        u32 rgb = 0;
        if (!parse_hex_rgb(val, &rgb))
            rc = -1;
        else
            pal_fg__ = rgb;
    }
    else if (ini__case_eq(key, "bg"))
    {
        u32 rgb = 0;
        if (!parse_hex_rgb(val, &rgb))
            rc = -1;
        else
            pal_bg__ = rgb;
    }
    else if (ini__case_eq(key, "cursor_color"))
    {
        u32 rgb = 0;
        if (!parse_hex_rgb(val, &rgb))
            rc = -1;
        else
            pal_cursor__ = rgb;
    }
    else if (ini__case_prefix(key, "color"))
    {
        i32 idx = -1;
        u32 rgb = 0;
        if (!ini__parse_i32_range(key + 5, 0, 15, &idx) || !parse_hex_rgb(val, &rgb))
            rc = -1;
        else
            pal_ansi__[idx] = rgb;
    }
    else if (ini__case_eq(key, "vt"))
    {
        i32 vn = 1;
        if (!ini__parse_i32_range(val, 1, VT_COUNT, &vn))
            rc = -1;
        else
        {
            active_vt__ = (int)(vn - 1);
            if (!vts__[active_vt__].is_init_)
                vt_reset_state__(&vts__[active_vt__]);
        }
    }
    else
    {
        rc = -1;
    }
    if (rc == 0)
    {
        if (is_geom)
            apply_resize_locked__();
        vt_redraw_active__();
        video__flush();
    }
    spin_unlock_irqrestore(&term_lock__, flags);
    if (rc == 0 && is_geom)
        console__notify_resize();
    return rc;
}
struct console_ini_ctx
{
    char font_name_[96];
    bool has_font_;
    int scale_;
    bool has_scale_;
    int pad_x_;
    bool has_pad_x_;
    char theme_[24];
    bool has_theme_;
    int cursor_;
    bool has_cursor_;
    int padding_;
    bool has_padding_;
    int scrollback_;
    bool has_scrollback_;
    u32 fg_;
    bool has_fg_;
    u32 bg_;
    bool has_bg_;
    u32 cursor_col_;
    bool has_cursor_col_;
    u32 ansi_[16];
    u16 ansi_mask_;
};
static int console_ini_visit(void *raw_ctx, int line, const char *sec, const char *key, const char *val, struct ini_diag *diag)
{
    (void)line;
    (void)diag;
    struct console_ini_ctx *ctx = (struct console_ini_ctx *)raw_ctx;
    if (ini__case_eq(sec, "Font"))
    {
        if (ini__case_eq(key, "name"))
        {
            strncpy(ctx->font_name_, val, sizeof(ctx->font_name_) - 1);
            ctx->font_name_[sizeof(ctx->font_name_) - 1] = '\0';
            ctx->has_font_ = true;
        }
        else if (ini__case_eq(key, "scale"))
        {
            i32 v = 0;
            if (ini__case_eq(val, "auto"))
            {
                ctx->scale_ = 0;
                ctx->has_scale_ = true;
            }
            else if (ini__parse_i32_range(val, 1, 3, &v))
            {
                ctx->scale_ = (int)v;
                ctx->has_scale_ = true;
            }
        }
        else if (ini__case_eq(key, "pad_x"))
        {
            i32 v = -1;
            if (ini__case_eq(val, "auto"))
            {
                ctx->pad_x_ = -1;
                ctx->has_pad_x_ = true;
            }
            else if (ini__parse_i32_range(val, 0, 2, &v))
            {
                ctx->pad_x_ = (int)v;
                ctx->has_pad_x_ = true;
            }
        }
    }
    else if (ini__case_eq(sec, "Display"))
    {
        if (ini__case_eq(key, "theme"))
        {
            strncpy(ctx->theme_, val, sizeof(ctx->theme_) - 1);
            ctx->theme_[sizeof(ctx->theme_) - 1] = '\0';
            ctx->has_theme_ = true;
        }
        else if (ini__case_eq(key, "cursor"))
        {
            if (ini__case_eq(val, "underline"))
            {
                ctx->cursor_ = VT_CUR_UNDERLINE;
                ctx->has_cursor_ = true;
            }
            else if (ini__case_eq(val, "block"))
            {
                ctx->cursor_ = VT_CUR_BLOCK;
                ctx->has_cursor_ = true;
            }
            else if (ini__case_eq(val, "bar"))
            {
                ctx->cursor_ = VT_CUR_BAR;
                ctx->has_cursor_ = true;
            }
        }
        else if (ini__case_eq(key, "padding"))
        {
            i32 v = 4;
            if (ini__parse_i32_range(val, 0, 32, &v))
            {
                ctx->padding_ = (int)v;
                ctx->has_padding_ = true;
            }
        }
        else if (ini__case_eq(key, "scrollback"))
        {
            i32 v = VT_DEFAULT_SB_LINES;
            if (ini__parse_i32_range(val, VT_MIN_SB_LINES, VT_MAX_SB_LINES, &v))
            {
                ctx->scrollback_ = (int)v;
                ctx->has_scrollback_ = true;
            }
        }
    }
    else if (ini__case_eq(sec, "Colors"))
    {
        u32 rgb = 0;
        if (ini__case_eq(key, "fg") && parse_hex_rgb(val, &rgb))
        {
            ctx->fg_ = rgb;
            ctx->has_fg_ = true;
        }
        else if (ini__case_eq(key, "bg") && parse_hex_rgb(val, &rgb))
        {
            ctx->bg_ = rgb;
            ctx->has_bg_ = true;
        }
        else if (ini__case_eq(key, "cursor") && parse_hex_rgb(val, &rgb))
        {
            ctx->cursor_col_ = rgb;
            ctx->has_cursor_col_ = true;
        }
        else if (ini__case_prefix(key, "color"))
        {
            i32 idx = -1;
            if (ini__parse_i32_range(key + 5, 0, 15, &idx) && parse_hex_rgb(val, &rgb))
            {
                ctx->ansi_[idx] = rgb;
                ctx->ansi_mask_ |= (u16)(1U << idx);
            }
        }
    }
    return 0;
}
void term__load_config(const char *path)
{
    if (!path || !path[0])
        return;
    struct vfs_node *node = vfs__open_node_abs(path, 0);
    if (!node)
        return;
    u32 sz = node->size_;
    if (sz == 0 || sz > 65536U)
    {
        vfs__rel_node(node);
        return;
    }
    char *buf = (char *)malloc_kern((usize)sz + 1U);
    if (!buf)
    {
        vfs__rel_node(node);
        return;
    }
    int n = vfs__node_pread(node, 0, (u8 *)buf, (int)sz);
    vfs__rel_node(node);
    if (n <= 0)
    {
        mfree_kern(buf);
        return;
    }
    buf[n] = '\0';
    struct console_ini_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    struct ini_diag diag;
    ini__parse(buf, true, console_ini_visit, &ctx, &diag);
    mfree_kern(buf);
    if (ctx.has_font_)
        font__load_file(ctx.font_name_);
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    if (ctx.has_scale_)
        font__set_scale(ctx.scale_);
    if (ctx.has_pad_x_)
        font__set_pad_x(ctx.pad_x_);
    if (ctx.has_padding_)
        vt_pad_px__ = ctx.padding_;
    if (ctx.has_scrollback_)
        vt_cfg_sb_lines__ = ctx.scrollback_;
    if (ctx.has_theme_)
        apply_theme_locked__(ctx.theme_);
    if (ctx.has_cursor_)
        cursor_style__ = (enum vt_cursor_style)ctx.cursor_;
    if (ctx.has_fg_)
        pal_fg__ = ctx.fg_;
    if (ctx.has_bg_)
        pal_bg__ = ctx.bg_;
    if (ctx.has_cursor_col_)
        pal_cursor__ = ctx.cursor_col_;
    for (int i = 0; i < 16; i++)
    {
        if (ctx.ansi_mask_ & (u16)(1U << i))
            pal_ansi__[i] = ctx.ansi_[i];
    }
    apply_resize_locked__();
    if (is_video_active() && !is_serial_console())
    {
        vt_redraw_active__();
        video__flush();
    }
    spin_unlock_irqrestore(&term_lock__, flags);
    console__notify_resize();
}
static void info_cat_str(char *dst, usize *pos, usize cap, const char *s)
{
    while (s && *s && *pos + 1 < cap)
        dst[(*pos)++] = *s++;
    dst[*pos] = '\0';
}
static void info_cat_u32(char *dst, usize *pos, usize cap, u32 v)
{
    char tmp[16];
    int n = 0;
    do
    {
        tmp[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v > 0);
    while (n > 0 && *pos + 1 < cap)
        dst[(*pos)++] = tmp[--n];
    dst[*pos] = '\0';
}
int term__format_info(char *out_buf, usize cap)
{
    if (!out_buf || cap < 2)
        return 0;
    u64 phys = 0;
    u8 *va = 0;
    u32 w = 0, h = 0, pitch = 0, bpp = 0;
    video__fetch_fb_info(&phys, &va, &w, &h, &pitch, &bpp);
    usize p = 0;
    out_buf[0] = '\0';
    info_cat_str(out_buf, &p, cap, "Framebuffer: ");
    if (is_video_active())
    {
        info_cat_u32(out_buf, &p, cap, w);
        info_cat_str(out_buf, &p, cap, "x");
        info_cat_u32(out_buf, &p, cap, h);
        info_cat_str(out_buf, &p, cap, "x");
        info_cat_u32(out_buf, &p, cap, bpp);
        info_cat_str(out_buf, &p, cap, "\n");
    }
    else
    {
        info_cat_str(out_buf, &p, cap, "inactive (serial)\n");
    }
    info_cat_str(out_buf, &p, cap, "Font:        ");
    info_cat_str(out_buf, &p, cap, font__active_name());
    if (font__is_auto())
        info_cat_str(out_buf, &p, cap, " [auto]");
    info_cat_str(out_buf, &p, cap, " (");
    info_cat_u32(out_buf, &p, cap, (u32)font__base_w());
    info_cat_str(out_buf, &p, cap, "x");
    info_cat_u32(out_buf, &p, cap, (u32)font__base_h());
    info_cat_str(out_buf, &p, cap, ", pad_x=");
    info_cat_u32(out_buf, &p, cap, (u32)font__pad_x());
    if (font__pad_x_mode() < 0)
        info_cat_str(out_buf, &p, cap, " auto");
    info_cat_str(out_buf, &p, cap, ")\nScale:       ");
    info_cat_u32(out_buf, &p, cap, (u32)font__scale());
    info_cat_str(out_buf, &p, cap, "x");
    if (font__scale_mode() == 0)
        info_cat_str(out_buf, &p, cap, " (auto)");
    info_cat_str(out_buf, &p, cap, "\nCell:        ");
    info_cat_u32(out_buf, &p, cap, (u32)term__cell_w());
    info_cat_str(out_buf, &p, cap, "x");
    info_cat_u32(out_buf, &p, cap, (u32)term__cell_h());
    info_cat_str(out_buf, &p, cap, " px\nGrid:        ");
    info_cat_u32(out_buf, &p, cap, (u32)term__cols());
    info_cat_str(out_buf, &p, cap, "x");
    info_cat_u32(out_buf, &p, cap, (u32)term__rows());
    info_cat_str(out_buf, &p, cap, " (padding=");
    info_cat_u32(out_buf, &p, cap, (u32)vt_pad_px__);
    info_cat_str(out_buf, &p, cap, " px)\nTheme:       ");
    info_cat_str(out_buf, &p, cap, theme_name__);
    info_cat_str(out_buf, &p, cap, "\nCursor:      ");
    info_cat_str(out_buf, &p, cap, (cursor_style__ == VT_CUR_BLOCK) ? "block" : ((cursor_style__ == VT_CUR_BAR) ? "bar" : "underline"));
    info_cat_str(out_buf, &p, cap, "\nScrollback:  ");
    info_cat_u32(out_buf, &p, cap, (u32)vt_cfg_sb_lines__);
    info_cat_str(out_buf, &p, cap, " lines\nActive VT:   ");
    info_cat_u32(out_buf, &p, cap, (u32)(active_vt__ + 1));
    info_cat_str(out_buf, &p, cap, " / ");
    info_cat_u32(out_buf, &p, cap, (u32)VT_COUNT);
    info_cat_str(out_buf, &p, cap, "\n");
    return (int)p;
}
static void vt__print_prompt(void)
{
    term__print("C:/> ");
    prompt_end_col__ = vts__[active_vt__].col_;
    input_pos__ = 0;
    input_buf__[0] = '\0';
}
void term__handle_key(char c)
{
    if (c == '\n')
    {
        term__print_char('\n');
        input_buf__[input_pos__] = '\0';
        vt__print_prompt();
        return;
    }
    if (c == '\b')
    {
        if (input_pos__ > 0 && vts__[active_vt__].col_ > prompt_end_col__)
        {
            input_pos__--;
            term__print_char('\b');
        }
        return;
    }
    if (input_pos__ < INPUT_BUF_SIZE - 1)
    {
        input_buf__[input_pos__++] = c;
        term__print_char(c);
    }
}

// end