// keyboard.h
// last updated: 19/11/2026
#pragma once
#include "types.h"
void kbd__init(void);
void kbd__irq(void);
void kbd__handle_hid_boot(const u8 report[8]);
char kbd__fetch_char(void);
char kbd__fetch_char_block(void);
int kbd__fetch_char_block_ex(char *out_c);
void kbd__flush_rx(void);
bool has_kbd_char(void);
void console__poll_serial(void);
void kbd__inject(const char *str);
bool is_serial_console(void);

// end