// editor_ui.c
// last updated: 17/11/2026
#include "editor_internal.h"
void ed__resize_reprobe(void)
{
    struct winsize ws = {0, 0, 0, 0};
    ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);
    int rows = (ws.ws_row >= 5 && ws.ws_row <= 240) ? (int)ws.ws_row : LINES;
    int cols = (ws.ws_col >= 20 && ws.ws_col <= 400) ? (int)ws.ws_col : COLS;
    if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO))
    {
        struct termios orig, raw_t;
        if (tcgetattr(STDIN_FILENO, &orig) == 0)
        {
            raw_t = orig;
            raw_t.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG);
            raw_t.c_cc[VMIN] = 0;
            raw_t.c_cc[VTIME] = 1;
            tcsetattr(STDIN_FILENO, TCSANOW, &raw_t);
            write(STDOUT_FILENO, "\033[999;999H\033[6n", 14);
            char resp[32];
            usize rlen = 0;
            while (rlen + 1 < sizeof(resp))
            {
                char c = 0;
                if (read(STDIN_FILENO, &c, 1) != 1)
                    break;
                resp[rlen++] = c;
                if (c == 'R')
                    break;
            }
            resp[rlen] = '\0';
            tcsetattr(STDIN_FILENO, TCSANOW, &orig);
            char *esc = strchr(resp, '[');
            if (esc)
            {
                char *semi = strchr(esc + 1, ';');
                char *rb = semi ? strchr(semi + 1, 'R') : NULL;
                if (semi && rb)
                {
                    int pr = atoi(esc + 1);
                    int pc = atoi(semi + 1);
                    if (pr >= 5 && pr <= 240 && pc >= 20 && pc <= 400)
                    {
                        rows = pr;
                        cols = pc;
                        struct winsize nws = {(u16)rows, (u16)cols, 0, 0};
                        ioctl(STDOUT_FILENO, TIOCSWINSZ, &nws);
                    }
                }
            }
        }
    }
    if (rows != LINES || cols != COLS)
        resizeterm(rows, cols);
}
static int fetch_gutter_width(void)
{
    if (!ed__.show_gutter_ || COLS < 48)
        return 0;
    int digits = 3;
    int n = ed__.numrows_;
    if (n >= 1000)
        digits = 4;
    if (n >= 10000)
        digits = 5;
    if (n >= 100000)
        digits = 6;
    return digits + 3;
}
int ed__view_rows(void)
{
    // leave 3 lines for header, status bar, and shortcuts
    int r = LINES - 3;
    return (r > 1) ? r : 1;
}
static int fetch_view_cols(void)
{
    int c = COLS - fetch_gutter_width();
    return (c > 4) ? c : 4;
}
static void scroll_view(void)
{
    if (ed__.numrows_ == 0)
    {
        ed__.cy_ = 0;
        ed__.cx_ = 0;
        ed__.rx_ = 0;
        ed__.rowoff_ = 0;
        ed__.coloff_ = 0;
        return;
    }
    if (ed__.cy_ < 0)
        ed__.cy_ = 0;
    if (ed__.cy_ >= ed__.numrows_)
        ed__.cy_ = ed__.numrows_ - 1;
    if (ed__.cx_ < 0)
        ed__.cx_ = 0;
    if (ed__.cx_ > ed__.rows_[ed__.cy_].size_)
        ed__.cx_ = ed__.rows_[ed__.cy_].size_;
    ed__.rx_ = ed__cx_to_rx(&ed__.rows_[ed__.cy_], ed__.cx_);
    int vrows = ed__view_rows();
    int vcols = fetch_view_cols();
    if (ed__.cy_ < ed__.rowoff_)
        ed__.rowoff_ = ed__.cy_;
    if (ed__.cy_ >= ed__.rowoff_ + vrows)
        ed__.rowoff_ = ed__.cy_ - vrows + 1;
    if (ed__.rx_ < ed__.coloff_)
        ed__.coloff_ = ed__.rx_;
    if (ed__.rx_ >= ed__.coloff_ + vcols)
        ed__.coloff_ = ed__.rx_ - vcols + 1;
}
static void draw_filled_bar(int y, chtype attr, const char *left, const char *right)
{
    wattrset(stdscr, (int)attr);
    move(y, 0);
    for (int x = 0; x < COLS; x++)
        addch(' ');
    int left_len = left ? (int)strlen(left) : 0;
    int right_len = right ? (int)strlen(right) : 0;
    int max_w = (y == LINES - 1) ? (COLS - 1) : COLS;
    if (left && left_len > 0)
    {
        int lim = (left_len < max_w) ? left_len : max_w;
        mvaddnstr(y, 0, left, lim);
    }
    if (right && right_len > 0 && max_w - right_len > left_len + 1)
        mvaddnstr(y, max_w - right_len, right, right_len);
    wattrset(stdscr, A_NORMAL);
}
static void draw_shortcut_bar(int y)
{
    static const struct
    {
        const char *key_;
        const char *desc_;
    } items[] = {
        {"^S", "Save"},
        {"^Q", "Quit"},
        {"^F", "Find"},
        {"^G", "GoTo"},
        {"^K", "Cut"},
        {"^U", "Paste"},
        {"^N", "Lines"},
        {"^L", "Resize"},
        {NULL, NULL}
    };
    wattrset(stdscr, COLOR_PAIR(_pair_default));
    move(y, 0);
    clrtoeol();
    int x = 0;
    int limit = COLS - 1;
    for (int i = 0; items[i].key_; i++)
    {
        int klen = (int)strlen(items[i].key_);
        int dlen = (int)strlen(items[i].desc_);
        int needed = klen + 1 + dlen + 2;
        if (x + needed > limit)
            break;
        wattrset(stdscr, COLOR_PAIR(_pair_badge) | A_REVERSE | A_BOLD);
        mvaddnstr(y, x, items[i].key_, klen);
        x += klen;
        wattrset(stdscr, COLOR_PAIR(_pair_default));
        mvaddch(y, x++, ' ');
        mvaddnstr(y, x, items[i].desc_, dlen);
        x += dlen;
        mvaddstr(y, x, "  ");
        x += 2;
    }
    wattrset(stdscr, A_NORMAL);
}
void ed__draw(const char *prompt_override, int prompt_cursor_x)
{
    scroll_view();
    char left_hdr[192];
    char right_hdr[80];
    const char *disp_name = ed__.filename_[0] ? ed__.filename_ : "[Untitled]";
    snprintf(left_hdr, sizeof(left_hdr), " TRIESTA EDIT %s  |  %s%s", EDIT_VERSION, disp_name, ed__.dirty_ ? " [modified]" : "");
    snprintf(right_hdr, sizeof(right_hdr), "%s ", ed__syntax_label());
    draw_filled_bar(0, COLOR_PAIR(_pair_header) | A_BOLD, left_hdr, right_hdr);
    int vrows = ed__view_rows();
    int vcols = fetch_view_cols();
    int gw = fetch_gutter_width();
    int num_digits = gw - 3;
    for (int y = 0; y < vrows; y++)
    {
        int screen_y = y + 1;
        int filerow = ed__.rowoff_ + y;
        move(screen_y, 0);
        wattrset(stdscr, COLOR_PAIR(_pair_default));
        clrtoeol();
        if (filerow >= ed__.numrows_)
        {
            if (gw > 0)
            {
                wattrset(stdscr, COLOR_PAIR(_pair_gutter) | A_DIM);
                mvaddch(screen_y, gw - 2, ':');
                wattrset(stdscr, A_NORMAL);
            }
            continue;
        }
        if (gw > 0)
        {
            char gbuf[24];
            snprintf(gbuf, sizeof(gbuf), "%*d | ", num_digits, filerow + 1);
            if (filerow == ed__.cy_)
                wattrset(stdscr, COLOR_PAIR(_pair_gutter_cur) | A_BOLD);
            else
                wattrset(stdscr, COLOR_PAIR(_pair_gutter) | A_DIM);
            mvaddnstr(screen_y, 0, gbuf, gw);
        }
        editor_row *row = &ed__.rows_[filerow];
        int len = row->rsize_ - ed__.coloff_;
        if (len < 0)
            len = 0;
        if (len > vcols)
            len = vcols;
        for (int j = 0; j < len; j++)
        {
            int r_idx = ed__.coloff_ + j;
            u8 ch = (u8)row->render_[r_idx];
            u8 hl = row->hl_ ? row->hl_[r_idx] : _hl_normal;
            mvwaddch(stdscr, screen_y, gw + j, (chtype)ch | ed__hl_to_attr(hl));
        }
        if (ed__.coloff_ > 0 && vcols > 2)
            mvwaddch(stdscr, screen_y, gw, (chtype)'<' | COLOR_PAIR(_pair_badge) | A_REVERSE);
        if (row->rsize_ - ed__.coloff_ > vcols && vcols > 2)
            mvwaddch(stdscr, screen_y, gw + vcols - 1, (chtype)'>' | COLOR_PAIR(_pair_badge) | A_REVERSE);
    }
    int status_y = LINES - 2;
    char pos_info[64];
    snprintf(pos_info, sizeof(pos_info), " Ln %d/%d  Col %d ", ed__.numrows_ ? (ed__.cy_ + 1) : 1, ed__.numrows_, ed__.rx_ + 1);
    if (prompt_override)
        draw_filled_bar(status_y, COLOR_PAIR(_pair_status) | A_REVERSE | A_BOLD, prompt_override, NULL);
    else
    {
        const char *msg = "";
        // ~5 seconds at 250 Hz tick rate
        if (ed__.statusmsg_[0] && (uptime() - ed__.status_tick_) < 1250)
            msg = ed__.statusmsg_;
        char padded_msg[180];
        if (msg[0])
            snprintf(padded_msg, sizeof(padded_msg), " %s", msg);
        else
            padded_msg[0] = '\0';
        draw_filled_bar(status_y, COLOR_PAIR(_pair_status) | A_REVERSE, padded_msg, pos_info);
    }
    draw_shortcut_bar(LINES - 1);
    if (prompt_override && prompt_cursor_x >= 0)
    {
        int px = prompt_cursor_x;
        if (px >= COLS - 1)
            px = COLS - 2;
        move(status_y, px);
    }
    else
    {
        int scr_y = (ed__.cy_ - ed__.rowoff_) + 1;
        int scr_x = gw + (ed__.rx_ - ed__.coloff_);
        if (scr_y < 1)
            scr_y = 1;
        if (scr_y > vrows)
            scr_y = vrows;
        if (scr_x < gw)
            scr_x = gw;
        if (scr_x >= COLS)
            scr_x = COLS - 1;
        move(scr_y, scr_x);
    }
    refresh();
}
char *ed__prompt(const char *label, void (*callback)(const char *, int))
{
    usize cap = 128;
    char *buf = (char *)malloc(cap);
    if (!buf)
        return NULL;
    usize len = 0;
    buf[0] = '\0';
    nodelay(stdscr, FALSE);
    while (!is_terminate__)
    {
        char line[256];
        snprintf(line, sizeof(line), " %s%s", label, buf);
        int cursor_x = 1 + (int)strlen(label) + (int)len;
        ed__draw(line, cursor_x);
        int c = getch();
        if (c == ERR)
            continue;
        if (c == KEY_BACKSPACE || c == 127 || c == '\b' || c == CTRL_KEY('h'))
        {
            if (len > 0)
                buf[--len] = '\0';
        }
        else if (c == 27 || c == CTRL_KEY('q') || c == CTRL_KEY('c'))
        {
            if (callback)
                callback(buf, 27);
            free(buf);
            return NULL;
        }
        else if (c == '\r' || c == '\n' || c == KEY_ENTER)
        {
            if (callback)
                callback(buf, '\n');
            if (len == 0)
            {
                free(buf);
                return NULL;
            }
            return buf;
        }
        else if (c == CTRL_KEY('l'))
            ed__resize_reprobe();
        else if (c >= 32 && c <= 126)
        {
            if (len + 2 >= cap)
            {
                cap *= 2;
                char *nb = (char *)realloc(buf, cap);
                if (!nb)
                    break;
                buf = nb;
            }
            buf[len++] = (char)c;
            buf[len] = '\0';
        }
        if (callback)
            callback(buf, c);
    }
    free(buf);
    return NULL;
}
static void find_cb(const char *query, int key)
{
    static int last_match__ = -1;
    static int dir__ = 1;
    static int saved_hl_line__ = -1;
    static u8 *saved_hl__ = NULL;
    if (saved_hl__)
    {
        if (saved_hl_line__ >= 0 && saved_hl_line__ < ed__.numrows_ && ed__.rows_[saved_hl_line__].hl_)
            memcpy(ed__.rows_[saved_hl_line__].hl_, saved_hl__, (usize)ed__.rows_[saved_hl_line__].rsize_);
        free(saved_hl__);
        saved_hl__ = NULL;
    }
    if (key == '\n' || key == 27)
    {
        last_match__ = -1;
        dir__ = 1;
        return;
    }
    if (key == KEY_RIGHT || key == KEY_DOWN)
        dir__ = 1;
    else if (key == KEY_LEFT || key == KEY_UP)
        dir__ = -1;
    else
    {
        last_match__ = -1;
        dir__ = 1;
    }
    if (!query || query[0] == '\0' || ed__.numrows_ == 0)
        return;
    if (last_match__ == -1)
        dir__ = 1;
    int current = last_match__;
    int qlen = (int)strlen(query);
    for (int i = 0; i < ed__.numrows_; i++)
    {
        current += dir__;
        if (current < 0)
            current = ed__.numrows_ - 1;
        else if (current >= ed__.numrows_)
            current = 0;
        editor_row *row = &ed__.rows_[current];
        char *match = row->render_ ? strstr(row->render_, query) : NULL;
        if (match)
        {
            last_match__ = current;
            ed__.cy_ = current;
            ed__.cx_ = ed__rx_to_cx(row, (int)(match - row->render_));
            if (row->hl_)
            {
                saved_hl_line__ = current;
                saved_hl__ = (u8 *)malloc((usize)row->rsize_);
                if (saved_hl__)
                {
                    memcpy(saved_hl__, row->hl_, (usize)row->rsize_);
                    int off = (int)(match - row->render_);
                    int mlen = (off + qlen <= row->rsize_) ? qlen : (row->rsize_ - off);
                    memset(&row->hl_[off], _hl_match, (usize)mlen);
                }
            }
            break;
        }
    }
}
void ed__find(void)
{
    int orig_cx = ed__.cx_, orig_cy = ed__.cy_;
    int orig_coloff = ed__.coloff_, orig_rowoff = ed__.rowoff_;
    char *q = ed__prompt("Find (Arrows = cycle, Esc = cancel): ", find_cb);
    if (q)
        free(q);
    else
    {
        ed__.cx_ = orig_cx;
        ed__.cy_ = orig_cy;
        ed__.coloff_ = orig_coloff;
        ed__.rowoff_ = orig_rowoff;
    }
}
void ed__goto_line(void)
{
    char *s = ed__prompt("Go to line: ", NULL);
    if (!s)
        return;
    int target = atoi(s);
    free(s);
    if (target < 1)
        target = 1;
    if (target > ed__.numrows_)
        target = ed__.numrows_;
    ed__.cy_ = target - 1;
    ed__.cx_ = 0;
    ed__set_status("Jumped to line %d", target);
}

// end