// editor_internal.h
// last updated: 17/11/2026
#pragma once
#include <curses.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <triesta_types.h>
#include <unistd.h>
#ifndef COLOR_DEFAULT
#define COLOR_DEFAULT (-1)
#endif
#ifndef KEY_CTRL_LEFT
#define KEY_CTRL_LEFT  (KEY_MAX + 1)
#define KEY_CTRL_RIGHT (KEY_MAX + 2)
#endif
#define EDIT_VERSION "2.0"
#define TAB_STOP     4
#define QUIT_CONFIRM 1
#define CTRL_KEY(k) ((k) & 0x1F)
enum color_pair
{
    _pair_default = 1,
    _pair_header = 2,
    _pair_status = 3,
    _pair_gutter = 4,
    _pair_gutter_cur = 5,
    _pair_badge = 6,
    _pair_comment = 7,
    _pair_keyword = 8,
    _pair_type = 9,
    _pair_string = 10,
    _pair_lit_number = 11,
    _pair_preproc = 12,
    _pair_match = 13
};
enum hl_kind
{
    _hl_normal = 0,
    _hl_comment,
    _hl_mlcomment,
    _hl_keyword,
    _hl_type,
    _hl_string,
    _hl_number,
    _hl_preproc,
    _hl_match
};
enum syntax_kind
{
    _syntax_none = 0,
    _syntax_c = 1,
    _syntax_conf = 2
};
typedef struct editor_row
{
    int idx_;
    int size_;
    int cap_;
    int rsize_;
    char *chars_;
    char *render_;
    u8 *hl_;
    bool is_mlcomment_;
    bool is_dirty_render_;
} editor_row;
struct editor_state
{
    int cx_;
    int cy_;
    int rx_;
    int rowoff_;
    int coloff_;
    int numrows_;
    int rows_cap_;
    editor_row *rows_;
    int dirty_;
    bool is_quit_armed_;
    bool show_gutter_;
    int syntax_mode_;
    int batch_depth_;
    char filename_[256];
    char statusmsg_[160];
    u64 status_tick_;
    char *cut_buf_;
    int cut_len_;
};
extern struct editor_state ed__;
extern volatile sig_atomic_t is_terminate__;
static inline bool is_ed_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
static inline bool is_ed_digit(int c)
{
    return c >= '0' && c <= '9';
}
static inline bool is_ed_alpha(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static inline bool is_ed_alnum(int c)
{
    return is_ed_alpha(c) || is_ed_digit(c);
}
static inline bool is_ed_sep(int c)
{
    return c == '\0' || is_ed_space(c) || strchr(",.()+-/*=~%<>[];:{}!&|^?", c) != NULL;
}
void ed__set_status(const char *fmt, ...);
void ed__detect_syntax(void);
const char *ed__syntax_label(void);
void ed__update_syntax(editor_row *row);
chtype ed__hl_to_attr(u8 hl);
int ed__cx_to_rx(const editor_row *row, int cx);
int ed__rx_to_cx(const editor_row *row, int rx);
void ed__update_row(editor_row *row);
void ed__begin_batch(void);
void ed__end_batch(void);
void ed__insert_row(int at, const char *s, int len);
void ed__del_row(int at);
void ed__row_del_char(editor_row *row, int at);
void ed__insert_char(int c);
void ed__insert_newline(void);
void ed__del_char(void);
void ed__cut_line(void);
void ed__paste_line(void);
void ed__open(const char *filename);
void ed__save(void);
int ed__view_rows(void);
void ed__draw(const char *prompt_override, int prompt_cursor_x);
char *ed__prompt(const char *label, void (*callback)(const char *, int));
void ed__find(void);
void ed__goto_line(void);
void ed__resize_reprobe(void);

// end