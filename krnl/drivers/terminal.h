// terminal.h
// last updated: 16/12/2026
#pragma once
#include "types.h"
struct termios;
struct winsize;
void term__init(void);
void term__set_title(const char *title);
void term__clear(void);
void term__print_char(char c);
void term__print(const char *str);
void term__scroll_view(int delta_lines);
void term__handle_key(char c);
int console__tcgets(struct termios *out_dst);
int console__tcsets(const struct termios *src);
int console__fetch_winsize(struct winsize *out_ws);
int console__set_winsize(const struct winsize *ws);
void console__flush_input(void);
int console__tty_read(u8 *out_buf, u32 count, bool is_nonblock);
bool is_console_raw(void);
bool is_console_echo(void);
bool is_console_echoe(void);
bool is_console_echok(void);
bool is_console_echonl(void);
bool is_console_sig(void);
bool is_console_icrnl(void);
bool is_console_igncr(void);
bool is_console_inlcr(void);
bool is_console_onlcr(void);
bool is_console_ixon(void);
bool is_console_tostop(void);
bool is_console_noflsh(void);
bool is_console_output_paused(void);
void console__set_output_paused(bool is_paused);
void console__wait_unpaused(void);
int console__check_bg_read(void);
int console__check_bg_write(void);
int console__check_bg_tcset(void);
int console__avail_bytes(void);
int console__fetch_vmin(void);
int console__fetch_vtime(void);
u8 console__fetch_cc(int idx);
void console__set_fg_pgrp(int pgid);
int console__fetch_fg_pgrp(void);

// end