// edit.c
// last updated: 17/11/2026
#include "edit/editor_internal.h"
struct editor_state ed__;
volatile sig_atomic_t is_terminate__ = 0;
void ed__set_status(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ed__.statusmsg_, sizeof(ed__.statusmsg_), fmt, ap);
    va_end(ap);
    ed__.status_tick_ = uptime();
}
static void move_word_left(void)
{
    if (ed__.numrows_ == 0)
        return;
    if (ed__.cx_ == 0 && ed__.cy_ > 0)
    {
        ed__.cy_--;
        ed__.cx_ = ed__.rows_[ed__.cy_].size_;
        return;
    }
    const char *s = ed__.rows_[ed__.cy_].chars_;
    while (ed__.cx_ > 0 && !is_ed_alnum((u8)s[ed__.cx_ - 1]))
        ed__.cx_--;
    while (ed__.cx_ > 0 && is_ed_alnum((u8)s[ed__.cx_ - 1]))
        ed__.cx_--;
}
static void move_word_right(void)
{
    if (ed__.numrows_ == 0)
        return;
    int sz = ed__.rows_[ed__.cy_].size_;
    if (ed__.cx_ >= sz && ed__.cy_ + 1 < ed__.numrows_)
    {
        ed__.cy_++;
        ed__.cx_ = 0;
        return;
    }
    const char *s = ed__.rows_[ed__.cy_].chars_;
    while (ed__.cx_ < sz && is_ed_alnum((u8)s[ed__.cx_]))
        ed__.cx_++;
    while (ed__.cx_ < sz && !is_ed_alnum((u8)s[ed__.cx_]))
        ed__.cx_++;
}
static void move_cursor(int key)
{
    if (ed__.numrows_ == 0)
        return;
    editor_row *row = (ed__.cy_ < ed__.numrows_) ? &ed__.rows_[ed__.cy_] : NULL;
    switch (key)
    {
        case KEY_LEFT:
            if (ed__.cx_ > 0)
                ed__.cx_--;
            else if (ed__.cy_ > 0)
            {
                ed__.cy_--;
                ed__.cx_ = ed__.rows_[ed__.cy_].size_;
            }
            break;
        case KEY_RIGHT:
            if (row && ed__.cx_ < row->size_)
                ed__.cx_++;
            else if (row && ed__.cx_ == row->size_ && ed__.cy_ + 1 < ed__.numrows_)
            {
                ed__.cy_++;
                ed__.cx_ = 0;
            }
            break;
        case KEY_UP:
            if (ed__.cy_ > 0)
                ed__.cy_--;
            break;
        case KEY_DOWN:
            if (ed__.cy_ + 1 < ed__.numrows_)
                ed__.cy_++;
            break;
    }
    row = (ed__.cy_ < ed__.numrows_) ? &ed__.rows_[ed__.cy_] : NULL;
    int rowlen = row ? row->size_ : 0;
    if (ed__.cx_ > rowlen)
        ed__.cx_ = rowlen;
}
// returns true when keypress opened a modal or changed terminal state
static bool process_key(int c)
{
    switch (c)
    {
        case '\r':
        case '\n':
        case KEY_ENTER:
            ed__insert_newline();
            ed__.is_quit_armed_ = false;
            return false;
        case KEY_BACKSPACE:
        case 127:
        case '\b':
            ed__del_char();
            ed__.is_quit_armed_ = false;
            return false;
        case KEY_DC:
            if (ed__.cy_ < ed__.numrows_)
            {
                if (ed__.cx_ < ed__.rows_[ed__.cy_].size_ || ed__.cy_ + 1 < ed__.numrows_)
                {
                    move_cursor(KEY_RIGHT);
                    ed__del_char();
                }
            }
            ed__.is_quit_armed_ = false;
            return false;
        case KEY_UP:
        case KEY_DOWN:
        case KEY_LEFT:
        case KEY_RIGHT:
            move_cursor(c);
            ed__.is_quit_armed_ = false;
            return false;
        case KEY_CTRL_LEFT:
            move_word_left();
            return false;
        case KEY_CTRL_RIGHT:
            move_word_right();
            return false;
        case KEY_HOME:
        case CTRL_KEY('a'):
            ed__.cx_ = 0;
            return false;
        case KEY_END:
        case CTRL_KEY('e'):
            if (ed__.cy_ < ed__.numrows_)
                ed__.cx_ = ed__.rows_[ed__.cy_].size_;
            return false;
        case KEY_PPAGE:
        {
            int step = ed__view_rows();
            ed__.cy_ -= step;
            if (ed__.cy_ < 0)
                ed__.cy_ = 0;
            if (ed__.cy_ < ed__.numrows_ && ed__.cx_ > ed__.rows_[ed__.cy_].size_)
                ed__.cx_ = ed__.rows_[ed__.cy_].size_;
            return false;
        }
        case KEY_NPAGE:
        {
            int step = ed__view_rows();
            ed__.cy_ += step;
            if (ed__.cy_ >= ed__.numrows_)
                ed__.cy_ = ed__.numrows_ - 1;
            if (ed__.cy_ < 0)
                ed__.cy_ = 0;
            if (ed__.cy_ < ed__.numrows_ && ed__.cx_ > ed__.rows_[ed__.cy_].size_)
                ed__.cx_ = ed__.rows_[ed__.cy_].size_;
            return false;
        }
        case '\t':
            for (int i = 0; i < TAB_STOP; i++)
                ed__insert_char(' ');
            ed__.is_quit_armed_ = false;
            return false;
        case KEY_BTAB:
            if (ed__.cy_ < ed__.numrows_)
            {
                for (int i = 0; i < TAB_STOP && ed__.rows_[ed__.cy_].size_ > 0 && ed__.rows_[ed__.cy_].chars_[0] == ' '; i++)
                {
                    ed__row_del_char(&ed__.rows_[ed__.cy_], 0);
                    if (ed__.cx_ > 0)
                        ed__.cx_--;
                }
            }
            return false;
        case CTRL_KEY('s'):
        case CTRL_KEY('o'):
            ed__save();
            ed__.is_quit_armed_ = false;
            return true;
        case CTRL_KEY('q'):
        case CTRL_KEY('x'):
            if (ed__.dirty_ && !ed__.is_quit_armed_)
            {
                ed__.is_quit_armed_ = true;
                ed__set_status("Unsaved changes; press Ctrl+Q again to discard, or Ctrl+S to save.");
                return true;
            }
            is_terminate__ = 1;
            return true;
        case CTRL_KEY('f'):
        case CTRL_KEY('w'):
            ed__find();
            ed__.is_quit_armed_ = false;
            return true;
        case CTRL_KEY('g'):
            ed__goto_line();
            ed__.is_quit_armed_ = false;
            return true;
        case CTRL_KEY('k'):
            ed__cut_line();
            ed__.is_quit_armed_ = false;
            return false;
        case CTRL_KEY('u'):
            ed__paste_line();
            ed__.is_quit_armed_ = false;
            return false;
        case CTRL_KEY('n'):
            ed__.show_gutter_ = !ed__.show_gutter_;
            ed__set_status("Line numbers %s", ed__.show_gutter_ ? "enabled" : "hidden");
            return true;
        case CTRL_KEY('l'):
        case KEY_RESIZE:
            ed__resize_reprobe();
            clearok(stdscr, TRUE);
            ed__set_status("Terminal resized to %dx%d", COLS, LINES);
            return true;
        default:
            if (c >= 32 && c <= 126)
            {
                ed__insert_char(c);
                ed__.is_quit_armed_ = false;
            }
            return false;
    }
}
static void on_signal(int sig)
{
    (void)sig;
    is_terminate__ = 1;
}
static void init_colors(void)
{
    start_color();
    use_default_colors();
    init_pair(_pair_default, COLOR_WHITE, COLOR_DEFAULT);
    init_pair(_pair_header, COLOR_WHITE, COLOR_BLUE);
    init_pair(_pair_status, COLOR_CYAN, COLOR_BLACK);
    init_pair(_pair_gutter, COLOR_CYAN, COLOR_DEFAULT);
    init_pair(_pair_gutter_cur, COLOR_YELLOW, COLOR_DEFAULT);
    init_pair(_pair_badge, COLOR_CYAN, COLOR_BLACK);
    init_pair(_pair_comment, COLOR_GREEN, COLOR_DEFAULT);
    init_pair(_pair_keyword, COLOR_YELLOW, COLOR_DEFAULT);
    init_pair(_pair_type, COLOR_CYAN, COLOR_DEFAULT);
    init_pair(_pair_string, COLOR_MAGENTA, COLOR_DEFAULT);
    init_pair(_pair_lit_number, COLOR_RED, COLOR_DEFAULT);
    init_pair(_pair_preproc, COLOR_BLUE, COLOR_DEFAULT);
    init_pair(_pair_match, COLOR_YELLOW, COLOR_BLACK);
}
int main(int argc, char **argv)
{
    if (argc > 1 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0))
    {
        printf("Usage: edit [filename]\n");
        printf("TriestaOS Curses Text Editor v%s\n\n", EDIT_VERSION);
        printf("Shortcuts:\n");
        printf("  Ctrl+S / Ctrl+O   Save file\n");
        printf("  Ctrl+Q / Ctrl+X   Quit editor\n");
        printf("  Ctrl+F / Ctrl+W   Incremental search\n");
        printf("  Ctrl+G            Jump to line number\n");
        printf("  Ctrl+K / Ctrl+U   Cut / Paste line\n");
        printf("  Ctrl+N            Toggle line numbers\n");
        printf("  Ctrl+L            Re-detect terminal window size n' redraw\n\n");
        return 0;
    }
    memset(&ed__, 0, sizeof(ed__));
    ed__.show_gutter_ = true;
    signal(SIGINT, SIG_IGN);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    if (!initscr())
    {
        printf("edit: failed to initialize curses screen\n\n");
        return 1;
    }
    raw();
    noecho();
    keypad(stdscr, TRUE);
    define_key("\033[1;5D", KEY_CTRL_LEFT);
    define_key("\033[1;5C", KEY_CTRL_RIGHT);
    curs_set(1);
    init_colors();
    if (argc >= 2)
        ed__open(argv[1]);
    else
    {
        ed__insert_row(0, "", 0);
        ed__.dirty_ = 0;
        ed__set_status("OK  |  Ctrl+S -> save  |  Ctrl+Q -> quit  |  Ctrl+L -> fit window");
    }
    while (!is_terminate__)
    {
        ed__draw(NULL, -1);
        nodelay(stdscr, FALSE);
        int ch = getch();
        if (ch == ERR)
            continue;
        bool is_modal = process_key(ch);
        // coalesce queued paste/key-repeats before syntax and redraw
        // pass
        if (!is_modal && !is_terminate__)
        {
            nodelay(stdscr, TRUE);
            ed__begin_batch();
            int prev_ch = ch;
            for (int batch = 0; batch < 4096 && !is_terminate__; batch++)
            {
                int next_ch = getch();
                if (next_ch == ERR)
                    break;
                if (prev_ch == '\r' && next_ch == '\n')
                {
                    prev_ch = next_ch;
                    continue;
                }
                prev_ch = next_ch;
                if (process_key(next_ch))
                    break;
            }
            ed__end_batch();
            nodelay(stdscr, FALSE);
        }
    }
    endwin();
    return 0;
}

// end