// vt_console.c
// last updated: 21/12/2026
#include "terminal_internal.h"
#include "drivers/keyboard.h"
#include "drivers/video.h"
#include "drivers/pty.h"
#include "core/lock.h"
#include "dlib/string.h"
#include "fonts/tt.h"
#include "mm/heap.h"
#define COL_TEAL 0x00008080
#define COL_GRAY 0x00C0C0C0
#define COL_DARK_BLUE 0x00000080
#define COL_BLACK 0x00000000
#define COL_WHITE 0x00FFFFFF
#define CLIENT_X 0
#define CLIENT_Y 0
#define CLIENT_W SCREEN_W
#define CLIENT_H SCREEN_H
#define LINE_HEIGHT 16
#define TERM_CELL_W 9
#define TERM_COLS (CLIENT_W / TERM_CELL_W)
#define TERM_ROWS (CLIENT_H / LINE_HEIGHT)
#define TERM_MAX_X (CLIENT_X + (TERM_COLS - 1) * TERM_CELL_W)
#define INPUT_BUF_SIZE 256
#define VT_SB_LINES 256
#define VT_SB_COLS 160
struct vt_sb_cell
{
    char ch_;
    u8 pad_[3];
    u32 fg_;
    u32 bg_;
};
static struct vt_sb_cell *vt_sb_buf__ = 0;
static int vt_sb_head__ = 0;
static int vt_sb_hist__ = 0;
static int vt_sb_view__ = 0;
static smp_spinlock_t term_lock__ = SMP_SPINLOCK_INIT;
static u32 cur_fg__ = COL_WHITE;
static u32 cur_bg__ = COL_BLACK;
static bool is_rev_video__ = false;
static bool is_bold__ = false;
static int cursor_x__ = CLIENT_X;
static int cursor_y__ = CLIENT_Y;
static int saved_cx__ = CLIENT_X;
static int saved_cy__ = CLIENT_Y;
static bool is_cursor_hidden__ = false;
static bool is_wrap_pend__ = false;
static char last_emit_ch__ = ' ';
static u8 *alt_screen_buf__ = 0;
static bool is_alt_screen__ = false;
static int alt_cx__ = CLIENT_X;
static int alt_cy__ = CLIENT_Y;
static u32 alt_fg__ = COL_WHITE;
static u32 alt_bg__ = COL_BLACK;
static bool alt_rev__ = false;
static bool alt_bold__ = false;
static int alt_saved_cx__ = CLIENT_X;
static int alt_saved_cy__ = CLIENT_Y;
static bool alt_hidden__ = false;
static bool alt_wrap_pend__ = false;
static char input_buf__[INPUT_BUF_SIZE];
static int input_pos__ = 0;
static int prompt_end_x__ = CLIENT_X;
// locked: caller holds term_lock__ ->
static int vt__sb_vis_rows__(void)
{
    int r = TERM_ROWS;
    if (r < 1)
        r = 1;
    if (r > VT_SB_LINES - 1)
        r = VT_SB_LINES - 1;
    return r;
}
// locked: caller holds term_lock__ ->
static int vt__sb_vis_cols__(void)
{
    int c = TERM_COLS;
    if (c < 1)
        c = 1;
    if (c > VT_SB_COLS)
        c = VT_SB_COLS;
    return c;
}
// locked: caller holds term_lock__ ->
static void vt__sb_clear_row__(int slot, u32 bg)
{
    if (!vt_sb_buf__ || slot < 0 || slot >= VT_SB_LINES)
        return;
    struct vt_sb_cell *row = vt_sb_buf__ + (usize)slot * VT_SB_COLS;
    for (int col = 0; col < VT_SB_COLS; col++)
    {
        row[col].ch_ = ' ';
        row[col].fg_ = COL_WHITE;
        row[col].bg_ = bg;
    }
}
// locked: caller holds term_lock__ ->
static void vt__sb_ensure__(void)
{
    if (vt_sb_buf__ || !is_video_active())
        return;
    usize sz = (usize)VT_SB_LINES * (usize)VT_SB_COLS * sizeof(struct vt_sb_cell);
    struct vt_sb_cell *buf = (struct vt_sb_cell *)malloc_kern(sz);
    if (!buf)
        return;
    vt_sb_buf__ = buf;
    vt_sb_head__ = 0;
    vt_sb_hist__ = 0;
    vt_sb_view__ = 0;
    for (int i = 0; i < VT_SB_LINES; i++)
        vt__sb_clear_row__(i, COL_BLACK);
}
// locked: caller holds term_lock__ ->
static void vt__sb_redraw__(void)
{
    if (!vt_sb_buf__ || !is_video_active())
        return;
    int rows = vt__sb_vis_rows__();
    int cols = vt__sb_vis_cols__();
    int top_slot = (vt_sb_head__ + VT_SB_LINES - vt_sb_view__) % VT_SB_LINES;
    fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_BLACK);
    for (int r = 0; r < rows; r++)
    {
        int slot = (top_slot + r) % VT_SB_LINES;
        struct vt_sb_cell *line = vt_sb_buf__ + (usize)slot * VT_SB_COLS;
        int y = CLIENT_Y + r * LINE_HEIGHT;
        for (int col = 0; col < cols; col++)
            font__draw_cell(CLIENT_X + col * TERM_CELL_W, y, line[col].ch_, line[col].fg_, line[col].bg_);
    }
}
// locked: caller holds term_lock__ ->
static void vt__sb_snap_live__(void)
{
    if (vt_sb_view__ <= 0)
        return;
    vt_sb_view__ = 0;
    vt__sb_redraw__();
}
static void vt__scroll_one_line(void)
{
    u32 eff_bg = is_rev_video__ ? cur_fg__ : cur_bg__;
    if (!is_alt_screen__)
    {
        vt__sb_ensure__();
        if (vt_sb_buf__)
        {
            int rows = vt__sb_vis_rows__();
            int max_hist = VT_SB_LINES - rows;
            vt_sb_head__ = (vt_sb_head__ + 1) % VT_SB_LINES;
            vt__sb_clear_row__((vt_sb_head__ + rows - 1) % VT_SB_LINES, eff_bg);
            if (vt_sb_hist__ < max_hist)
                vt_sb_hist__++;
        }
    }
    video__scroll_up(LINE_HEIGHT, eff_bg);
}
static void vt__check_scroll(void)
{
    while (cursor_y__ + LINE_HEIGHT > CLIENT_Y + CLIENT_H)
    {
        vt__scroll_one_line();
        cursor_y__ -= LINE_HEIGHT;
    }
}
static void vt__draw_cursor(bool show)
{
    if (is_cursor_hidden__)
        show = false;
    u32 eff_fg = is_rev_video__ ? cur_bg__ : cur_fg__;
    u32 eff_bg = is_rev_video__ ? cur_fg__ : cur_bg__;
    int cx = cursor_x__;
    if (cx > TERM_MAX_X)
        cx = TERM_MAX_X;
    int y = cursor_y__ + LINE_HEIGHT - 2;
    fill_rect(cx, y, TERM_CELL_W, 2, show ? eff_fg : eff_bg);
}
// locked: caller holds term_lock__ ->
static void vt__clear__(void)
{
    u32 eff_bg = is_rev_video__ ? cur_fg__ : cur_bg__;
    if (!is_alt_screen__ && vt_sb_buf__)
    {
        int rows = vt__sb_vis_rows__();
        for (int r = 0; r < rows; r++)
            vt__sb_clear_row__((vt_sb_head__ + r) % VT_SB_LINES, eff_bg);
        vt_sb_view__ = 0;
    }
    fill_rect(0, 0, SCREEN_W, SCREEN_H, eff_bg);
    cursor_x__ = CLIENT_X;
    cursor_y__ = CLIENT_Y;
    is_wrap_pend__ = false;
}
static void vt__enter_alt_screen(void)
{
    if (is_alt_screen__)
        return;
    u64 buf_sz = (u64)SCREEN_W * SCREEN_H * 4;
    if (!alt_screen_buf__)
        alt_screen_buf__ = (u8 *)malloc_kern(buf_sz);
    if (alt_screen_buf__)
        video__save_screen(alt_screen_buf__);
    alt_cx__ = cursor_x__;
    alt_cy__ = cursor_y__;
    alt_fg__ = cur_fg__;
    alt_bg__ = cur_bg__;
    alt_rev__ = is_rev_video__;
    alt_bold__ = is_bold__;
    alt_saved_cx__ = saved_cx__;
    alt_saved_cy__ = saved_cy__;
    alt_hidden__ = is_cursor_hidden__;
    alt_wrap_pend__ = is_wrap_pend__;
    is_alt_screen__ = true;
    is_wrap_pend__ = false;
    vt__clear__();
}
static void vt__leave_alt_screen(void)
{
    if (!is_alt_screen__)
        return;
    u64 buf_sz = (u64)SCREEN_W * SCREEN_H * 4;
    if (alt_screen_buf__)
        video__restore_screen(alt_screen_buf__);
    cursor_x__ = alt_cx__;
    cursor_y__ = alt_cy__;
    cur_fg__ = alt_fg__;
    cur_bg__ = alt_bg__;
    is_rev_video__ = alt_rev__;
    is_bold__ = alt_bold__;
    saved_cx__ = alt_saved_cx__;
    saved_cy__ = alt_saved_cy__;
    is_cursor_hidden__ = alt_hidden__;
    is_wrap_pend__ = alt_wrap_pend__;
    is_alt_screen__ = false;
    video__mark_dirty(0, 0, SCREEN_W, SCREEN_H);
    video__flush();
}
static void vt__fmt_cpr(char out_cpr[32])
{
    int row = (cursor_y__ - CLIENT_Y) / LINE_HEIGHT + 1;
    int col = (cursor_x__ - CLIENT_X) / TERM_CELL_W + 1;
    if (col < 1)
        col = 1;
    if (col > TERM_COLS)
        col = TERM_COLS;
    int pos = 0;
    out_cpr[pos++] = '\033';
    out_cpr[pos++] = '[';
    char r_buf[16];
    int r_len = 0;
    int tr = row;
    do
    {
        r_buf[r_len++] = (char)('0' + (tr % 10));
        tr /= 10;
    } while (tr > 0);
    while (r_len > 0)
        out_cpr[pos++] = r_buf[--r_len];
    out_cpr[pos++] = ';';
    char c_buf[16];
    int c_len = 0;
    int tc = col;
    do
    {
        c_buf[c_len++] = (char)('0' + (tc % 10));
        tc /= 10;
    } while (tc > 0);
    while (c_len > 0)
        out_cpr[pos++] = c_buf[--c_len];
    out_cpr[pos++] = 'R';
    out_cpr[pos] = '\0';
}
void term__init(void)
{
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_BLACK);
    cursor_x__ = CLIENT_X;
    cursor_y__ = CLIENT_Y;
    is_wrap_pend__ = false;
    input_pos__ = 0;
    input_buf__[0] = '\0';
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
    vt__clear__();
    vt__draw_cursor(true);
    spin_unlock_irqrestore(&term_lock__, flags);
}
// locked: caller holds term_lock__ ->
static void vt__advance_tab__(void)
{
    int col = (cursor_x__ - CLIENT_X) / TERM_CELL_W;
    int next_col = ((col / 8) + 1) * 8;
    if (next_col >= TERM_COLS)
        next_col = TERM_COLS - 1;
    cursor_x__ = CLIENT_X + next_col * TERM_CELL_W;
    is_wrap_pend__ = false;
}
// locked: caller holds term_lock__ ->
static void vt__emit_char__(char c, bool do_onlcr)
{
    if (c == '\n')
    {
        is_wrap_pend__ = false;
        if (do_onlcr)
            cursor_x__ = CLIENT_X;
        cursor_y__ += LINE_HEIGHT;
        vt__check_scroll();
        return;
    }
    if (c == '\r')
    {
        is_wrap_pend__ = false;
        cursor_x__ = CLIENT_X;
        return;
    }
    if (c == '\t')
    {
        vt__advance_tab__();
        return;
    }
    if (c == '\b')
    {
        if (is_wrap_pend__)
        {
            is_wrap_pend__ = false;
        }
        else if (cursor_x__ > CLIENT_X)
        {
            cursor_x__ -= TERM_CELL_W;
            if (cursor_x__ < CLIENT_X)
                cursor_x__ = CLIENT_X;
        }
        return;
    }
    if ((u8)c < 32)
        return;
    if (is_wrap_pend__)
    {
        is_wrap_pend__ = false;
        cursor_x__ = CLIENT_X;
        cursor_y__ += LINE_HEIGHT;
        vt__check_scroll();
    }
    if (!is_alt_screen__)
    {
        vt__sb_snap_live__();
        vt__sb_ensure__();
    }
    u32 eff_fg = is_rev_video__ ? cur_bg__ : cur_fg__;
    u32 eff_bg = is_rev_video__ ? cur_fg__ : cur_bg__;
    if (!is_alt_screen__ && vt_sb_buf__)
    {
        int col = (cursor_x__ - CLIENT_X) / TERM_CELL_W;
        int row = (cursor_y__ - CLIENT_Y) / LINE_HEIGHT;
        if (row >= 0 && row < vt__sb_vis_rows__() && col >= 0 && col < vt__sb_vis_cols__())
        {
            int slot = (vt_sb_head__ + row) % VT_SB_LINES;
            struct vt_sb_cell *cell = &vt_sb_buf__[(usize)slot * VT_SB_COLS + (usize)col];
            cell->ch_ = c;
            cell->fg_ = eff_fg;
            cell->bg_ = eff_bg;
        }
    }
    font__draw_cell(cursor_x__, cursor_y__, c, eff_fg, eff_bg);
    if (cursor_x__ >= TERM_MAX_X)
    {
        cursor_x__ = TERM_MAX_X;
        is_wrap_pend__ = true;
    }
    else
    {
        cursor_x__ += TERM_CELL_W;
    }
    last_emit_ch__ = c;
}
void term__print_char(char c)
{
    bool has_vid = is_video_active();
    if (!has_vid || !is_kbd_console())
    {
        char buf[2] = {c, '\0'};
        term__serial_puts(buf);
    }
    if (!has_vid || is_serial_console())
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    vt__draw_cursor(false);
    vt__emit_char__(c, is_console_onlcr());
    vt__draw_cursor(true);
    spin_unlock_irqrestore(&term_lock__, flags);
}
static u32 vt__ansi_256(int idx)
{
    static const u32 base16__[16] =
        {
            0x00000000, 0x00AA0000, 0x0000AA00, 0x00AA5500,
            0x000000AA, 0x00AA00AA, 0x0000AAAA, 0x00C0C0C0,
            0x00555555, 0x00FF5555, 0x0055FF55, 0x00FFFF55,
            0x005555FF, 0x00FF55FF, 0x0055FFFF, 0x00FFFFFF};
    if (idx < 0 || idx > 255)
        return COL_WHITE;
    if (idx < 16)
        return base16__[idx];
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
// locked: caller holds term_lock__ ->
static void vt__apply_sgr__(const int *params, int param_cnt)
{
    for (int i = 0; i < param_cnt; i++)
    {
        int code = params[i];
        if (code == 0)
        {
            cur_fg__ = COL_WHITE;
            cur_bg__ = COL_BLACK;
            is_rev_video__ = false;
            is_bold__ = false;
        }
        else if (code == 1)
            is_bold__ = true;
        else if (code == 2 || code == 22)
            is_bold__ = false;
        else if (code == 7)
            is_rev_video__ = true;
        else if (code == 27)
            is_rev_video__ = false;
        else if (code == 38 || code == 48)
        {
            bool is_bg = (code == 48);
            if (i + 2 < param_cnt && params[i + 1] == 5)
            {
                u32 rgb = vt__ansi_256(params[i + 2]);
                if (is_bg)
                    cur_bg__ = rgb;
                else
                    cur_fg__ = rgb;
                i += 2;
            }
            else if (i + 4 < param_cnt && params[i + 1] == 2)
            {
                u32 r = (u32)(params[i + 2] & 0xFF);
                u32 g = (u32)(params[i + 3] & 0xFF);
                u32 b = (u32)(params[i + 4] & 0xFF);
                u32 rgb = (r << 16) | (g << 8) | b;
                if (is_bg)
                    cur_bg__ = rgb;
                else
                    cur_fg__ = rgb;
                i += 4;
            }
        }
        else if (code == 30)
            cur_fg__ = 0x00000000;
        else if (code == 31)
            cur_fg__ = 0x00FF0000;
        else if (code == 32)
            cur_fg__ = 0x0000FF00;
        else if (code == 33)
            cur_fg__ = 0x00FFD700;
        else if (code == 34)
            cur_fg__ = 0x0066CCFF;
        else if (code == 35)
            cur_fg__ = 0x00FF00FF;
        else if (code == 36)
            cur_fg__ = COL_TEAL;
        else if (code == 37 || code == 39)
            cur_fg__ = COL_WHITE;
        else if (code == 40)
            cur_bg__ = 0x00000000;
        else if (code == 41)
            cur_bg__ = 0x00800000;
        else if (code == 42)
            cur_bg__ = 0x00008000;
        else if (code == 43)
            cur_bg__ = 0x00808000;
        else if (code == 44)
            cur_bg__ = COL_DARK_BLUE;
        else if (code == 45)
            cur_bg__ = 0x00800080;
        else if (code == 46)
            cur_bg__ = COL_TEAL;
        else if (code == 47)
            cur_bg__ = COL_GRAY;
        else if (code == 49)
            cur_bg__ = COL_BLACK;
        else if (code == 90)
            cur_fg__ = 0x00808080;
        else if (code == 91)
            cur_fg__ = 0x00FF4444;
        else if (code == 92)
            cur_fg__ = 0x0044FF44;
        else if (code == 93)
            cur_fg__ = 0x00FFFF44;
        else if (code == 94)
            cur_fg__ = 0x0044AAFF;
        else if (code == 95)
            cur_fg__ = 0x00FF44FF;
        else if (code == 96)
            cur_fg__ = 0x0044FFFF;
        else if (code == 97)
            cur_fg__ = 0x00FFFFFF;
        else if (code >= 100 && code <= 107)
            cur_bg__ = COL_GRAY;
    }
}
void term__print(const char *str)
{
    if (!str)
        return;
    bool has_vid = is_video_active();
    if (!has_vid || !is_kbd_console())
        term__serial_puts(str);
    if (!has_vid || is_serial_console())
        return;
    if (__builtin_expect(alt_screen_buf__ == 0 && SCREEN_W > 0 && SCREEN_H > 0, 0))
    {
        for (const char *q = str; *q; q++)
        {
            if (q[0] == '\033' && q[1] == '[' && q[2] == '?')
            {
                alt_screen_buf__ = (u8 *)malloc_kern((u64)SCREEN_W * SCREEN_H * 4);
                break;
            }
        }
    }
    char cpr_reply[32];
    bool send_cpr = false;
    irq_flags_t tflags;
    spin_lock_irqsave(&term_lock__, &tflags);
    vt__draw_cursor(false);
    bool do_onlcr = is_console_onlcr();
    while (*str)
    {
        char c = *str++;
        if (c == '\033')
        {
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
                while ((u8)*str >= 0x20 && (u8)*str <= 0x2F)
                    str++;
                char cmd = *str ? *str++ : '\0';
                if (cmd == 'm' && priv == 0)
                {
                    vt__apply_sgr__(params, param_cnt);
                }
                else if (cmd == 'J')
                {
                    u32 eff_bg = is_rev_video__ ? cur_fg__ : cur_bg__;
                    if (params[0] == 2 || params[0] == 3)
                    {
                        vt__clear__();
                    }
                    else if (params[0] == 1)
                    {
                        if (cursor_y__ > CLIENT_Y)
                            fill_rect(CLIENT_X, CLIENT_Y, CLIENT_W, cursor_y__ - CLIENT_Y, eff_bg);
                        fill_rect(CLIENT_X, cursor_y__, cursor_x__ - CLIENT_X + 9, LINE_HEIGHT, eff_bg);
                    }
                    else
                    {
                        fill_rect(cursor_x__, cursor_y__, (CLIENT_X + CLIENT_W) - cursor_x__, LINE_HEIGHT, eff_bg);
                        if (cursor_y__ + LINE_HEIGHT < CLIENT_Y + CLIENT_H)
                            fill_rect(CLIENT_X, cursor_y__ + LINE_HEIGHT, CLIENT_W, (CLIENT_Y + CLIENT_H) - (cursor_y__ + LINE_HEIGHT), eff_bg);
                    }
                }
                else if (cmd == 'H' || cmd == 'f')
                {
                    int y = params[0] ? params[0] : 1;
                    int x = params[1] ? params[1] : 1;
                    cursor_x__ = CLIENT_X + (x - 1) * TERM_CELL_W;
                    cursor_y__ = CLIENT_Y + (y - 1) * LINE_HEIGHT;
                    if (cursor_x__ < CLIENT_X)
                        cursor_x__ = CLIENT_X;
                    if (cursor_x__ > TERM_MAX_X)
                        cursor_x__ = TERM_MAX_X;
                    if (cursor_y__ < CLIENT_Y)
                        cursor_y__ = CLIENT_Y;
                    if (cursor_y__ > CLIENT_Y + CLIENT_H - LINE_HEIGHT)
                        cursor_y__ = CLIENT_Y + CLIENT_H - LINE_HEIGHT;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'G' || cmd == '`')
                {
                    int x = params[0] ? params[0] : 1;
                    cursor_x__ = CLIENT_X + (x - 1) * TERM_CELL_W;
                    if (cursor_x__ < CLIENT_X)
                        cursor_x__ = CLIENT_X;
                    if (cursor_x__ > TERM_MAX_X)
                        cursor_x__ = TERM_MAX_X;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'd')
                {
                    int y = params[0] ? params[0] : 1;
                    cursor_y__ = CLIENT_Y + (y - 1) * LINE_HEIGHT;
                    if (cursor_y__ < CLIENT_Y)
                        cursor_y__ = CLIENT_Y;
                    if (cursor_y__ > CLIENT_Y + CLIENT_H - LINE_HEIGHT)
                        cursor_y__ = CLIENT_Y + CLIENT_H - LINE_HEIGHT;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'A')
                {
                    int n = params[0] ? params[0] : 1;
                    cursor_y__ -= n * LINE_HEIGHT;
                    if (cursor_y__ < CLIENT_Y)
                        cursor_y__ = CLIENT_Y;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'B')
                {
                    int n = params[0] ? params[0] : 1;
                    cursor_y__ += n * LINE_HEIGHT;
                    if (cursor_y__ > CLIENT_Y + CLIENT_H - LINE_HEIGHT)
                        cursor_y__ = CLIENT_Y + CLIENT_H - LINE_HEIGHT;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'E')
                {
                    int n = params[0] ? params[0] : 1;
                    cursor_x__ = CLIENT_X;
                    cursor_y__ += n * LINE_HEIGHT;
                    if (cursor_y__ > CLIENT_Y + CLIENT_H - LINE_HEIGHT)
                        cursor_y__ = CLIENT_Y + CLIENT_H - LINE_HEIGHT;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'F')
                {
                    int n = params[0] ? params[0] : 1;
                    cursor_x__ = CLIENT_X;
                    cursor_y__ -= n * LINE_HEIGHT;
                    if (cursor_y__ < CLIENT_Y)
                        cursor_y__ = CLIENT_Y;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'C')
                {
                    int n = params[0] ? params[0] : 1;
                    cursor_x__ += n * TERM_CELL_W;
                    if (cursor_x__ > TERM_MAX_X)
                        cursor_x__ = TERM_MAX_X;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'D')
                {
                    int n = params[0] ? params[0] : 1;
                    cursor_x__ -= n * TERM_CELL_W;
                    if (cursor_x__ < CLIENT_X)
                        cursor_x__ = CLIENT_X;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'X')
                {
                    int n = params[0] ? params[0] : 1;
                    int w = n * TERM_CELL_W;
                    if (cursor_x__ + w > CLIENT_X + CLIENT_W)
                        w = (CLIENT_X + CLIENT_W) - cursor_x__;
                    u32 eff_bg = is_rev_video__ ? cur_fg__ : cur_bg__;
                    if (w > 0)
                        fill_rect(cursor_x__, cursor_y__, w, LINE_HEIGHT, eff_bg);
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'S')
                {
                    int n = params[0] ? params[0] : 1;
                    if (n > TERM_ROWS)
                        n = TERM_ROWS;
                    u32 eff_bg = is_rev_video__ ? cur_fg__ : cur_bg__;
                    video__scroll_up(n * LINE_HEIGHT, eff_bg);
                }
                else if (cmd == 'b')
                {
                    int n = params[0] ? params[0] : 1;
                    if (n > TERM_COLS)
                        n = TERM_COLS;
                    while (n-- > 0)
                        vt__emit_char__(last_emit_ch__, do_onlcr);
                }
                else if (cmd == 'K')
                {
                    u32 eff_bg = is_rev_video__ ? cur_fg__ : cur_bg__;
                    if (params[0] == 0)
                        fill_rect(cursor_x__, cursor_y__, (CLIENT_X + CLIENT_W) - cursor_x__, LINE_HEIGHT, eff_bg);
                    else if (params[0] == 1)
                        fill_rect(CLIENT_X, cursor_y__, cursor_x__ - CLIENT_X + TERM_CELL_W, LINE_HEIGHT, eff_bg);
                    else if (params[0] == 2)
                        fill_rect(CLIENT_X, cursor_y__, CLIENT_W, LINE_HEIGHT, eff_bg);
                    is_wrap_pend__ = false;
                }
                else if (cmd == 's')
                {
                    saved_cx__ = cursor_x__;
                    saved_cy__ = cursor_y__;
                }
                else if (cmd == 'u')
                {
                    cursor_x__ = saved_cx__;
                    cursor_y__ = saved_cy__;
                    if (cursor_x__ > TERM_MAX_X)
                        cursor_x__ = TERM_MAX_X;
                    is_wrap_pend__ = false;
                }
                else if (cmd == 'h' && priv == '?')
                {
                    if (params[0] == 25)
                        is_cursor_hidden__ = false;
                    else if (params[0] == 1049 || params[0] == 47 || params[0] == 1047)
                        vt__enter_alt_screen();
                }
                else if (cmd == 'l' && priv == '?')
                {
                    if (params[0] == 25)
                        is_cursor_hidden__ = true;
                    else if (params[0] == 1049 || params[0] == 47 || params[0] == 1047)
                        vt__leave_alt_screen();
                }
                else if (cmd == 'n' && params[0] == 6 && priv == 0)
                {
                    if (!is_serial_console())
                    {
                        vt__fmt_cpr(cpr_reply);
                        send_cpr = true;
                    }
                }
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
                saved_cx__ = cursor_x__;
                saved_cy__ = cursor_y__;
            }
            else if (*str == '8')
            {
                str++;
                cursor_x__ = saved_cx__;
                cursor_y__ = saved_cy__;
                if (cursor_x__ > TERM_MAX_X)
                    cursor_x__ = TERM_MAX_X;
                is_wrap_pend__ = false;
            }
            else if (*str == 'M')
            {
                str++;
                cursor_y__ -= LINE_HEIGHT;
                if (cursor_y__ < CLIENT_Y)
                    cursor_y__ = CLIENT_Y;
                is_wrap_pend__ = false;
            }
            else if (*str == 'c')
            {
                str++;
                cur_fg__ = COL_WHITE;
                cur_bg__ = COL_BLACK;
                is_rev_video__ = false;
                is_bold__ = false;
                vt__clear__();
            }
            else if (*str)
            {
                str++;
            }
            continue;
        }
        vt__emit_char__(c, do_onlcr);
    }
    vt__draw_cursor(true);
    spin_unlock_irqrestore(&term_lock__, tflags);
    if (send_cpr)
        kbd__inject(cpr_reply);
}
void term__scroll_view(int delta_lines)
{
    if (!is_video_active() || is_serial_console() || delta_lines == 0)
        return;
    irq_flags_t flags;
    spin_lock_irqsave(&term_lock__, &flags);
    if (is_alt_screen__ || !vt_sb_buf__ || vt_sb_hist__ <= 0)
    {
        spin_unlock_irqrestore(&term_lock__, flags);
        return;
    }
    int next_view = vt_sb_view__ + delta_lines;
    if (next_view < 0)
        next_view = 0;
    if (next_view > vt_sb_hist__)
        next_view = vt_sb_hist__;
    if (next_view != vt_sb_view__)
    {
        vt_sb_view__ = next_view;
        vt__sb_redraw__();
        if (vt_sb_view__ == 0)
            vt__draw_cursor(true);
        video__flush();
    }
    spin_unlock_irqrestore(&term_lock__, flags);
}
static void vt__print_prompt(void)
{
    term__print("C:/> ");
    prompt_end_x__ = cursor_x__;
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
        if (input_pos__ > 0 && cursor_x__ > prompt_end_x__)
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